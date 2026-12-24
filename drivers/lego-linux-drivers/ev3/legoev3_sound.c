// SPDX-License-Identifier: GPL-2.0-only
/*
 * LEGO MINDSTORMS EV3 sound driver
 *
 * Copyright (C) 2013-2014,2016-2017 David Lechner <david@lechnology.com>
 * Copyright (C) 2014 Franz Detro <franz.detro@gmx.de>
 *
 * This driver is a combination of:
 *
 * "Writing an ALSA Driver"
 * <https://www.kernel.org/doc/htmldocs/writing-an-alsa-driver>
 * Copyright (c) 2002-2005 Takashi Iwai <tiwai@suse.de>
 *
 * BeagleBoard/GSoC/2010 Projects/Pulse Width Modulation
 * <http://elinux.org/BeagleBoard/GSoC/2010_Projects/Pulse_Width_Modulation>
 * Copyright (c) 2010 Varun Jewalikar
 *
 * d_sound.c from LEGO® MINDSTORMS EV3
 * Copyright (C) 2010-2013 The LEGO Group
 */

/**
 * DOC: userspace
 *
 * The ``snd-legoev3`` module provedes an `ALSA`_ driver for PCM playback and a
 * Linux input device with sound capabilities (``EV_SND``) for producing tones.
 *
 * The ALSA driver can be used with standard tools such as ``alsamixer`` and
 * ``aplay``. Tones can be produced by using the ``beep`` command, ioctls such
 * as ``KDMKTONE`` (must run on local console or as root for ioctls) or by
 * writing ``SND_*`` events to the event device (must be member of ``input``
 * group for this).
 *
 * .. _ALSA: https://en.wikipedia.org/wiki/Advanced_Linux_Sound_Architecture
 */

#include <linux/gpio/consumer.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pwm.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#include <sound/control.h>
#include <sound/core.h>
#include <sound/initval.h>
#include <sound/pcm.h>


#define DRIVER_NAME	"snd-legoev3"

/*--- configuration defines ---*/

#define BUFFER_SIZE	(128 * 1024)
/* kept allocated all the time, anything bigger only during playback */
#define PREALLOC_SIZE	(32 * 1024)
#define TONE_MIN_HZ	100
#define TONE_MAX_HZ	10000
#define MAX_VOLUME	256
#define PCM_PWM_PERIOD	(NSEC_PER_SEC / 64000)

/*--- module parameters ---*/

static unsigned int max_sample_rate = 22050;

module_param(max_sample_rate, uint, 0444);
MODULE_PARM_DESC(max_sample_rate, "Maximum sample rate, range [8000..48000].");

/*--- private declarations ---*/

struct snd_legoev3 {
	struct gpio_desc	*ena_gpio;
	struct pwm_device	*pwm;
	struct input_dev	*input_dev;
	struct snd_card		*card;
	struct snd_pcm		*pcm;
	struct work_struct	 disable_work;
	struct hrtimer		 pcm_timer;
	struct work_struct	 pcm_period_work;
	struct snd_pcm_substream *substream;
	unsigned int		 tone_frequency;
	unsigned int		 tone_volume;
	ktime_t			 pcm_timer_period;
	size_t			 pcm_playback_ptr;
	unsigned int		 pcm_callback_count;
	unsigned int		 pcm_volume;
	bool			 requested_enabled;
	bool			 is_enabled;
};

/*--- common functions ---*/

/*
 * Beep events arrive with a spinlock held and samples are written from a hard
 * irq, so the sleeping pwm_config() must not be used there.
 */
static int snd_legoev3_pwm_config(struct pwm_device *pwm, u64 duty, u64 period)
{
	struct pwm_state state;

	if (pwm_might_sleep(pwm))
		return -EOPNOTSUPP;

	pwm_get_state(pwm, &state);
	state.duty_cycle = duty;
	state.period = period;

	return pwm_apply_atomic(pwm, &state);
}

static int snd_legoev3_enable(struct snd_legoev3 *chip)
{
	chip->requested_enabled = true;
	cancel_work(&chip->disable_work);
	gpiod_set_value(chip->ena_gpio, 1);
	chip->is_enabled = true;

	return 0;
};

static void snd_legoev3_disable(struct snd_legoev3 *chip)
{
	chip->requested_enabled = false;
	schedule_work(&chip->disable_work);
}

static void snd_legoev3_disable_work(struct work_struct *work)
{
	struct snd_legoev3 *chip =
			container_of(work, struct snd_legoev3, disable_work);

	/*
	 * we can't call cancel_delayed_work_sync in atomic context, so we have
	 * to manage race conditions ourselves.
	 */
	if (unlikely(chip->requested_enabled))
		return;

	chip->is_enabled = false;
	gpiod_set_value(chip->ena_gpio, 0);
}

/*--- tone/beep mode ---*/

static int snd_legoev3_apply_tone_volume(struct snd_legoev3 *chip)
{
	int duty;

	/*
	 * This could overflow an int in the calculations when period is min
	 * (1/100Hz) and volume is max (256). Also using 6.25% duty cycle as
	 * 100% volume, hence the >> 3. Any higher and we get distortion in
	 * the sound.
	 */
	duty = (pwm_get_period(chip->pwm) * chip->tone_volume / MAX_VOLUME) >> 4;

	return snd_legoev3_pwm_config(chip->pwm, duty, pwm_get_period(chip->pwm));
}

static int snd_legoev3_do_tone(struct snd_legoev3 *chip, int hz)
{
	int err;

	/* check if PCM playback is active */
	if (hrtimer_is_queued(&chip->pcm_timer))
		return -EBUSY;

	if (hz <= 0) {
		err = snd_legoev3_pwm_config(chip->pwm, 0, pwm_get_period(chip->pwm));
		if (err < 0)
			return err;
		snd_legoev3_disable(chip);
		chip->tone_frequency = 0;
		return 0;
	}
	if (hz < TONE_MIN_HZ)
		hz = TONE_MIN_HZ;
	if (hz > TONE_MAX_HZ)
		hz = TONE_MAX_HZ;
	/*
	 * Just setting the period here - duty cycle is set in
	 * snd_legoev3_apply_tone_volume().
	 */
	err = snd_legoev3_pwm_config(chip->pwm, 0, NSEC_PER_SEC / hz);
	if (err < 0)
		return err;

	err = snd_legoev3_apply_tone_volume(chip);
	if (err < 0)
		return err;

	snd_legoev3_enable(chip);
	chip->tone_frequency = hz;

	return 0;
}

static int snd_legoev3_beep_event(struct input_dev *input, unsigned int type,
				unsigned int code, int hz)
{
	struct snd_legoev3 *chip = input_get_drvdata(input);

	switch (code) {
	case SND_BELL:
		if (hz)
			hz = 1000;
		break;
	case SND_TONE:
		break;
	default:
		return -1;
	}

	snd_legoev3_do_tone(chip, hz);

	return 0;
}

static int snd_legoev3_input_device_create(struct snd_card *card)
{
	struct snd_legoev3 *chip = card->private_data;
	struct input_dev *input;
	int err;

	input = devm_input_allocate_device(card->dev);
	if (!input)
		return -ENOMEM;

	input->name = card->shortname;
	input->event = snd_legoev3_beep_event;
	input_set_capability(input, EV_SND, SND_BELL);
	input_set_capability(input, EV_SND, SND_TONE);
	input_set_drvdata(input, chip);

	err = input_register_device(input);
	if (err < 0)
		return err;

	chip->input_dev = input;

	return 0;
}

/*--- ALSA PCM device ---*/

static const struct snd_pcm_hardware snd_legoev3_playback_hw = {
	.info = (SNDRV_PCM_INFO_MMAP |
		 SNDRV_PCM_INFO_MMAP_VALID |
		 SNDRV_PCM_INFO_INTERLEAVED),
	.formats           = SNDRV_PCM_FMTBIT_S16_LE,
	.rates             = SNDRV_PCM_RATE_CONTINUOUS,
	.rate_min          = 8000,
	.rate_max          = 48000,
	.channels_min      = 1,
	.channels_max      = 1,
	.buffer_bytes_max  = BUFFER_SIZE,
	.period_bytes_min  = 4096,
	.period_bytes_max  = BUFFER_SIZE,
	.periods_min       = 1,
	.periods_max       = 1024,
};

/*
 * snd_pcm_period_elapsed() can stop the stream and takes too long for the hard
 * irq that has to write a sample every few microseconds, so it runs in softirq
 * context.
 */
static void snd_legoev3_period_work(struct work_struct *work)
{
	struct snd_legoev3 *chip =
			container_of(work, struct snd_legoev3, pcm_period_work);

	snd_pcm_period_elapsed(chip->substream);
}

static enum hrtimer_restart snd_legoev3_pcm_timer_callback(struct hrtimer *timer)
{
	struct snd_legoev3 *chip = container_of(timer, struct snd_legoev3, pcm_timer);
	struct snd_pcm_substream *substream = chip->substream;
	struct snd_pcm_runtime *runtime = substream->runtime;
	struct pwm_device *pwm = chip->pwm;
	const size_t buffer_size = snd_pcm_lib_buffer_bytes(substream);
	const size_t frame_size = frames_to_bytes(runtime, 1);
	size_t period_size, frames;
	long duty;

	/*
	 * When the interrupt comes late, the samples that should have been
	 * played in the meantime are skipped. Otherwise the sound would get
	 * slower and deeper whenever the system is busy.
	 */
	frames = hrtimer_forward_now(&chip->pcm_timer, chip->pcm_timer_period);
	frames = clamp(frames, 1, buffer_size / frame_size);

	/*
	 * Take care of notifying alsa every when we are done playing back
	 * a period.
	 */
	period_size = snd_pcm_lib_period_bytes(substream);
	chip->pcm_callback_count += frames * frame_size;
	if (chip->pcm_callback_count >= period_size) {
		chip->pcm_callback_count %= period_size;
		queue_work(system_bh_wq, &chip->pcm_period_work);
	}

	/* the newest sample that is due */
	duty = *(short *)(runtime->dma_area +
			  (chip->pcm_playback_ptr + (frames - 1) * frame_size) %
			  buffer_size);
	/* do volume scaling while value is signed */
	duty *= chip->pcm_volume;
	duty /= MAX_VOLUME;
	/* then convert to unsigned and scale to pwm period */
	duty += SHRT_MAX;
	duty *= pwm_get_period(pwm);
	duty /= USHRT_MAX;

	/*
	 * FIXME: Setting the buffer data to 0 here because there is a tendency
	 * to replay part of a sample at the end of playback. If we can figure
	 * out how to detect the end of playback, we wouldn't need to do this.
	 */
	while (frames--) {
		*(short *)(runtime->dma_area + chip->pcm_playback_ptr) = 0;
		chip->pcm_playback_ptr += frame_size;
		if (chip->pcm_playback_ptr >= buffer_size)
			chip->pcm_playback_ptr = 0;
	}

	snd_legoev3_pwm_config(pwm, duty, pwm_get_period(pwm));

	return HRTIMER_RESTART;
}


static int snd_legoev3_pcm_playback_open(struct snd_pcm_substream *substream)
{
	struct snd_legoev3 *chip = snd_pcm_substream_chip(substream);
	struct snd_pcm_runtime *runtime = substream->runtime;
	int err;

	/* start at 50% duty cycle to prevent speaker pop */
	err = snd_legoev3_pwm_config(chip->pwm, PCM_PWM_PERIOD / 2, PCM_PWM_PERIOD);
	if (err < 0)
		return err;

	runtime->hw = snd_legoev3_playback_hw;
	runtime->hw.rate_max = clamp(max_sample_rate, 8000U, 48000U);
	chip->substream = substream;


	return 0;
}

static int snd_legoev3_pcm_sync_stop(struct snd_pcm_substream *substream)
{
	struct snd_legoev3 *chip = snd_pcm_substream_chip(substream);

	hrtimer_cancel(&chip->pcm_timer);
	cancel_work_sync(&chip->pcm_period_work);

	return 0;
}

static int snd_legoev3_pcm_playback_close(struct snd_pcm_substream *substream)
{
	/* Should already be stopped, but just in case... */
	return snd_legoev3_pcm_sync_stop(substream);
}

static int snd_legoev3_pcm_prepare(struct snd_pcm_substream *substream)
{
	struct snd_legoev3 *chip = snd_pcm_substream_chip(substream);

	chip->pcm_playback_ptr = 0;
	chip->pcm_callback_count = 0;


	return 0;
}

static int snd_legoev3_pcm_trigger(struct snd_pcm_substream *substream, int cmd)
{
	struct snd_legoev3 *chip = snd_pcm_substream_chip(substream);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		if (chip->tone_frequency || hrtimer_is_queued(&chip->pcm_timer))
			return -EBUSY;
		snd_legoev3_enable(chip);
		chip->pcm_timer_period = ktime_set(0,
				NSEC_PER_SEC / substream->runtime->rate);
		hrtimer_start(&chip->pcm_timer, chip->pcm_timer_period,
			      HRTIMER_MODE_REL);
		break;
	case SNDRV_PCM_TRIGGER_STOP:
		snd_legoev3_disable(chip);
		hrtimer_cancel(&chip->pcm_timer);
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static snd_pcm_uframes_t
snd_legoev3_pcm_pointer(struct snd_pcm_substream *substream)
{
	struct snd_legoev3 *chip = snd_pcm_substream_chip(substream);

	return bytes_to_frames(substream->runtime, chip->pcm_playback_ptr);
}

static const struct snd_pcm_ops snd_legoev3_playback_ops = {
	.open		= snd_legoev3_pcm_playback_open,
	.close		= snd_legoev3_pcm_playback_close,
	.prepare	= snd_legoev3_pcm_prepare,
	.trigger	= snd_legoev3_pcm_trigger,
	.sync_stop	= snd_legoev3_pcm_sync_stop,
	.pointer	= snd_legoev3_pcm_pointer,
};

static int snd_legoev3_new_pcm(struct snd_legoev3 *chip)
{
	struct snd_pcm *pcm;
	int err;

	err = snd_pcm_new(chip->card, "PWM", 0, 1, 0, &pcm);
	if (err < 0)
		return err;

	strscpy(pcm->name, chip->card->shortname);
	chip->pcm = pcm;
	pcm->private_data = chip;

	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK,
		&snd_legoev3_playback_ops);

	return snd_pcm_set_managed_buffer_all(pcm, SNDRV_DMA_TYPE_CONTINUOUS,
					      NULL, PREALLOC_SIZE, BUFFER_SIZE);
}

/*--- volume controls ---*/

static int snd_legoev3_volume_control_info(struct snd_kcontrol *kcontrol,
					 struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = MAX_VOLUME;

	return 0;
}

static int snd_legoev3_tone_volume_control_get(struct snd_kcontrol *kcontrol,
					     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_legoev3 *chip = snd_kcontrol_chip(kcontrol);
	ucontrol->value.integer.value[0] = chip->tone_volume;

	return 0;
}

static int snd_legoev3_tone_volume_control_put(struct snd_kcontrol *kcontrol,
					     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_legoev3 *chip = snd_kcontrol_chip(kcontrol);
	int value = clamp(ucontrol->value.integer.value[0], 0L, (long)MAX_VOLUME);
	int changed = 0;

	if (chip->tone_volume != value) {
		chip->tone_volume = value;

		/* if tone playback is running, apply volume */
		if (chip->tone_frequency)
			snd_legoev3_apply_tone_volume(chip);

		changed = 1;
	}

	return changed;
}

static int snd_legoev3_pcm_volume_control_get(struct snd_kcontrol *kcontrol,
					    struct snd_ctl_elem_value *ucontrol)
{
	struct snd_legoev3 *chip = snd_kcontrol_chip(kcontrol);
	ucontrol->value.integer.value[0] = chip->pcm_volume;

	return 0;
}

static int snd_legoev3_pcm_volume_control_put(struct snd_kcontrol *kcontrol,
					    struct snd_ctl_elem_value *ucontrol)
{
	struct snd_legoev3 *chip = snd_kcontrol_chip(kcontrol);
	int value = clamp(ucontrol->value.integer.value[0], 0L, (long)MAX_VOLUME);
	int changed = 0;

	if (chip->pcm_volume != value) {
		chip->pcm_volume = value;

		changed = 1;
	}

	return changed;
}

static const struct snd_kcontrol_new tone_volume_control = {
	.iface	= SNDRV_CTL_ELEM_IFACE_MIXER,
	.name	= "Beep Playback Volume",
	.index	= 0,
	.access	= SNDRV_CTL_ELEM_ACCESS_READWRITE,
	.info	= snd_legoev3_volume_control_info,
	.get	= snd_legoev3_tone_volume_control_get,
	.put	= snd_legoev3_tone_volume_control_put
};

static const struct snd_kcontrol_new pcm_volume_control = {
	.iface	= SNDRV_CTL_ELEM_IFACE_MIXER,
	.name	= "PCM Playback Volume",
	.index	= 0,
	.access	= SNDRV_CTL_ELEM_ACCESS_READWRITE,
	.info	= snd_legoev3_volume_control_info,
	.get	= snd_legoev3_pcm_volume_control_get,
	.put	= snd_legoev3_pcm_volume_control_put
};

/*--- platform sound device ---*/

static int snd_legoev3_create(struct snd_card *card, struct pwm_device *pwm,
			    struct gpio_desc *gpio)
{
	struct snd_legoev3 *chip = card->private_data;
	int err;

	chip->card = card;
	chip->pwm = pwm;
	chip->ena_gpio = gpio;
	chip->tone_volume = MAX_VOLUME;
	chip->pcm_volume = MAX_VOLUME;
	INIT_WORK(&chip->disable_work, snd_legoev3_disable_work);
	INIT_WORK(&chip->pcm_period_work, snd_legoev3_period_work);
	hrtimer_setup(&chip->pcm_timer, &snd_legoev3_pcm_timer_callback, CLOCK_MONOTONIC, HRTIMER_MODE_REL);

	err = snd_legoev3_new_pcm(chip);
	if (err < 0)
		return err;

	err = snd_ctl_add(card, snd_ctl_new1(&tone_volume_control, chip));
	if (err < 0)
		return err;

	return snd_ctl_add(card, snd_ctl_new1(&pcm_volume_control, chip));
}

/* Runs after the card and the beep device are gone, nobody enables it again. */
static void snd_legoev3_silence(void *data)
{
	pwm_disable(data);
}

static void snd_legoev3_card_free(struct snd_card *card)
{
	struct snd_legoev3 *chip = card->private_data;

	if (chip->ena_gpio) {
		cancel_work_sync(&chip->disable_work);
		gpiod_set_value(chip->ena_gpio, 0);
	}
}

static int snd_legoev3_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const char *label = "LEGO MINDSTORMS EV3 Speaker";
	struct gpio_desc *ena_gpio;
	struct pwm_device *pwm;
	struct pwm_state state;
	struct snd_card *card;
	int err;

	of_property_read_string(dev->of_node, "label", &label);

	ena_gpio = devm_gpiod_get(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(ena_gpio))
		return dev_err_probe(dev, PTR_ERR(ena_gpio), "Failed to get gpio\n");

	pwm = devm_pwm_get(dev, "speaker");
	if (IS_ERR(pwm))
		return dev_err_probe(dev, PTR_ERR(pwm), "Failed to get pwm\n");

	if (pwm_might_sleep(pwm))
		return dev_err_probe(dev, -EINVAL,
				     "PWM cannot be used from atomic context\n");

	pwm_init_state(pwm, &state);
	state.enabled = true;
	state.duty_cycle = 0;
	err = pwm_apply_might_sleep(pwm, &state);
	if (err < 0)
		return dev_err_probe(dev, err, "Failed to enable pwm\n");
	err = devm_add_action_or_reset(dev, snd_legoev3_silence, pwm);
	if (err)
		return err;

	err = snd_devm_card_new(dev, -1, "legoev3", THIS_MODULE,
				sizeof(struct snd_legoev3), &card);
	if (err < 0)
		return dev_err_probe(dev, err, "Failed to create sound card\n");

	strscpy(card->driver, DRIVER_NAME);
	strscpy(card->shortname, label);
	snprintf(card->longname, sizeof(card->longname), "%s connected to %s",
		 card->shortname, dev_name(pwmchip_parent(pwm->chip)));

	err = snd_legoev3_create(card, pwm, ena_gpio);
	if (err < 0)
		return dev_err_probe(dev, err, "Failed to create sound device\n");
	card->private_free = snd_legoev3_card_free;

	err = snd_card_register(card);
	if (err < 0)
		return dev_err_probe(dev, err, "Failed to register sound card\n");

	/* registered last, so the beep device always goes away before the card */
	err = snd_legoev3_input_device_create(card);
	if (err < 0)
		return dev_err_probe(dev, err, "Failed to create beep device\n");

	return 0;
}

static const struct of_device_id of_snd_legoev3_match[] = {
	{ .compatible = "ev3dev,ev3-sound", },
	{ }
};
MODULE_DEVICE_TABLE(of, of_snd_legoev3_match);

static struct platform_driver snd_legoev3_platform_driver = {
	.driver = {
		.name		= DRIVER_NAME,
		.of_match_table = of_snd_legoev3_match,
	},
	.probe = snd_legoev3_probe,
};
module_platform_driver(snd_legoev3_platform_driver);

MODULE_DESCRIPTION("LEGO MINDSTORMS EV3 speaker driver");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:" DRIVER_NAME);
