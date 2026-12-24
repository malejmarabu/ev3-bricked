// SPDX-License-Identifier: GPL-2.0
/*
 * PRU Driver for LEGO MINDSTORMS EV3
 *
 * Copyright (C) 2018 David Lechner <david@lechnology.com>
 */

#include <linux/completion.h>
#include <linux/gpio/consumer.h>
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/sw_trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/trigger.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/leds.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/rpmsg.h>
#include <linux/types.h>
#include <linux/workqueue.h>

#include "ev3_pru_motors.h"

/* from PRU */

#define EV3_PRU_TACHO_RING_BUF_SIZE 256 /* must be power of 2! */

/* the gpios of the LEDs can show up later than the PRU */
#define EV3_PRU_GPIO_RETRY_MS	50
#define EV3_PRU_GPIO_RETRIES	200

enum ev3_pru_tacho_msg_type {
	/* Host >< PRU: request memory map address of ring buffer data */
	EV3_PRU_TACHO_MSG_DATA_ADDR,
};

struct ev3_pru_tacho_msg {
	u32 type;
	u32 value;
};

enum ev3_pru_tacho {
	EV3_PRU_TACHO_A,
	EV3_PRU_TACHO_B,
	EV3_PRU_TACHO_C,
	EV3_PRU_TACHO_D,
	NUM_EV3_PRU_TACHO
};

enum ev3_pru_pwm {
	EV3_PRU_PWM_0,
	EV3_PRU_PWM_1,
	EV3_PRU_PWM_2,
	EV3_PRU_PWM_3,
	NUM_EV3_PRU_PWM
};

struct ev3_pru_tacho_remote_data {
	u32 position[NUM_EV3_PRU_TACHO][EV3_PRU_TACHO_RING_BUF_SIZE];
	u32 timestamp[NUM_EV3_PRU_TACHO][EV3_PRU_TACHO_RING_BUF_SIZE];
	u32 head[NUM_EV3_PRU_TACHO];
	u8 pwm[NUM_EV3_PRU_PWM];
};

/* end from PRU */

struct ev3_pru_led {
	struct led_classdev cdev;
	char name[30];
	u8 idx;
};

struct ev3_tacho_rpmsg_data {
	struct work_struct init_work;
	struct delayed_work led_work;
	struct ev3_pru_tacho_remote_data __iomem *remote_data;
	struct iio_dev *indio_dev;
	struct ev3_pru_led led[NUM_EV3_PRU_PWM];
	struct rpmsg_device *rpdev;
	struct completion completion;
	u32 last_value;
	unsigned int led_retries;
};

static int ev3_tacho_rpmsg_cb(struct rpmsg_device *rpdev, void *data, int len,
			      void *p, u32 src)
{
	struct ev3_tacho_rpmsg_data *priv = dev_get_drvdata(&rpdev->dev);
	struct ev3_pru_tacho_msg *msg = data;

	if (len < sizeof(*msg))
		return -EINVAL;

	switch (msg->type) {
	case EV3_PRU_TACHO_MSG_DATA_ADDR:
		priv->last_value = msg->value;
		complete(&priv->completion);
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static void ev3_pru_led_brightness_set(struct led_classdev *led_cdev,
				       enum led_brightness value)
{
	struct ev3_pru_led *led =
		container_of(led_cdev, struct ev3_pru_led, cdev);
	struct ev3_tacho_rpmsg_data *priv =
		container_of(led, struct ev3_tacho_rpmsg_data, led[led->idx]);

	writeb(value, &priv->remote_data->pwm[led->idx]);
}

static void ev3_pru_led_init_one(struct ev3_tacho_rpmsg_data *priv,
				 enum ev3_pru_pwm pwm)
{
	struct device *dev = &priv->rpdev->dev;
	int ret;

	snprintf(priv->led[pwm].name, 30, "led%d:%s:brick-status",
		 pwm < 2 ? 0 : 1,
		 ((pwm & 0x1) ^ ((pwm & 0x2) >> 1)) ? "green" : "red");
	priv->led[pwm].idx = pwm;
	priv->led[pwm].cdev.name = priv->led[pwm].name;
	priv->led[pwm].cdev.default_trigger = NULL;
	priv->led[pwm].cdev.brightness_set = ev3_pru_led_brightness_set;

	ret = devm_led_classdev_register(dev, &priv->led[pwm].cdev);
	if (ret < 0)
		dev_warn(dev, "Failed to register led %d (%d)\n", pwm, ret);
}

static u32 ev3_pru_tacho_get_head(struct ev3_pru_tacho_remote_data __iomem *data,
				  enum ev3_pru_tacho index)
{
	return readl(&data->head[index]) & (EV3_PRU_TACHO_RING_BUF_SIZE - 1);
}

static s32 ev3_pru_tacho_get_position(struct ev3_pru_tacho_remote_data __iomem *data,
				      enum ev3_pru_tacho index)
{
	return readl(&data->position[index][ev3_pru_tacho_get_head(data, index)]);
}

static int ev3_pru_tacho_get_freq(struct ev3_pru_tacho_remote_data __iomem *data,
				  enum ev3_pru_tacho index)
{
	u32 head = ev3_pru_tacho_get_head(data, index);
	u32 tail;
	s32 head_pos, tail_pos;
	u32 head_time, tail_time;
	u32 x = 0;

	head_pos = readl(&data->position[index][head]);
	head_time = readl(&data->timestamp[index][head]);

	do {
		/*
		 * tacho counts are not equidistant, so we need to use multiple
		 * of 4 to get accurate values
		 */
		x += 4;

		tail = (head - x) & (EV3_PRU_TACHO_RING_BUF_SIZE - 1);

		tail_pos = readl(&data->position[index][tail]);
		tail_time = readl(&data->timestamp[index][tail]);

		if (head_pos == tail_pos)
			return 0;

		/*
		 * we need delta_t to be >= 20ms to be reasonably accurate.
		 * timer is 24MHz, thus * 3 / 125 converts to ns
		 */
		if (head_time - tail_time >= 20 * NSEC_PER_MSEC * 3 / 125)
			break;
	} while (x < 64);

	/* avoid divide by 0 - motor probably hasn't moved yet */
	if (head_time == tail_time)
		return 0;

	/* timer is 24MHz */
	return div_s64((s64)(head_pos - tail_pos) * 24000000,
			head_time - tail_time);
}

static irqreturn_t ev3_pru_tacho_trigger_handler(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct ev3_tacho_rpmsg_data *priv = iio_priv(indio_dev);
	struct ev3_pru_tacho_remote_data __iomem *data = priv->remote_data;
	s32 buffer[2 * NUM_EV3_PRU_TACHO];
	unsigned int bit, i = 0;

	/* even channels are positions, odd ones are speeds */
	for_each_set_bit(bit, indio_dev->active_scan_mask, ARRAY_SIZE(buffer)) {
		if (bit & 1)
			buffer[i++] = ev3_pru_tacho_get_freq(data, bit / 2);
		else
			buffer[i++] = ev3_pru_tacho_get_position(data, bit / 2);
	}

	iio_push_to_buffers(indio_dev, buffer);
	iio_trigger_notify_done(indio_dev->trig);

	return IRQ_HANDLED;
}

static int ev3_pru_tacho_read_raw(struct iio_dev *indio_dev,
				  const struct iio_chan_spec *chan,
				  int *val, int *val2, long mask)
{
	struct ev3_tacho_rpmsg_data *priv = iio_priv(indio_dev);
	struct ev3_pru_tacho_remote_data __iomem *data = priv->remote_data;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		*val = ev3_pru_tacho_get_position(data, chan->channel);
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_PROCESSED:
		*val = ev3_pru_tacho_get_freq(data, chan->channel);
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

#define EV3_PRU_IIO_MOTOR(n) {						\
		.type = IIO_COUNT,					\
		.indexed = 1,						\
		.channel = EV3_PRU_TACHO_##n,				\
		.scan_index = EV3_PRU_TACHO_##n * 2,			\
		.scan_type = {						\
			.sign = 's',					\
			.realbits = 32,					\
			.storagebits = 32,				\
		},							\
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),		\
		.datasheet_name = "Motor##n",				\
	},								\
	{								\
		.type = IIO_VELOCITY,					\
		.indexed = 1,						\
		.channel = EV3_PRU_TACHO_##n,				\
		.scan_index = EV3_PRU_TACHO_##n * 2 + 1,		\
		.scan_type = {						\
			.sign = 's',					\
			.realbits = 32,					\
			.storagebits = 32,				\
		},							\
		.info_mask_separate = BIT(IIO_CHAN_INFO_PROCESSED),	\
		.datasheet_name = "Motor##n",				\
	}

static const struct iio_chan_spec ev3_tacho_rpmsg_channels[] = {
	EV3_PRU_IIO_MOTOR(A),
	EV3_PRU_IIO_MOTOR(B),
	EV3_PRU_IIO_MOTOR(C),
	EV3_PRU_IIO_MOTOR(D),
};

static const struct iio_info ev3_pru_tacho_iio_info = {
	.read_raw = ev3_pru_tacho_read_raw,
};

static void ev3_pru_led_work(struct work_struct *work)
{
	struct ev3_tacho_rpmsg_data *priv = container_of(to_delayed_work(work),
				struct ev3_tacho_rpmsg_data, led_work);
	struct device *dev = &priv->rpdev->dev;
	struct gpio_descs *gpios;
	int i;

	gpios = devm_gpiod_get_array(dev, "pwm", GPIOD_OUT_LOW);
	if (PTR_ERR_OR_ZERO(gpios) == -EPROBE_DEFER
	    && priv->led_retries++ < EV3_PRU_GPIO_RETRIES) {
		schedule_delayed_work(&priv->led_work,
				      msecs_to_jiffies(EV3_PRU_GPIO_RETRY_MS));
		return;
	}
	if (IS_ERR(gpios)) {
		dev_warn(dev, "Failed to get pwm gpios (%ld)\n", PTR_ERR(gpios));
		return;
	}

	for (i = 0; i < NUM_EV3_PRU_PWM; i++)
		ev3_pru_led_init_one(priv, i);
}

static void ev3_tacho_destroy_trigger(void *trigger)
{
	iio_sw_trigger_destroy(trigger);
}

static int ev3_tacho_setup(struct ev3_tacho_rpmsg_data *priv)
{
	struct device *dev = &priv->rpdev->dev;
	struct iio_dev *indio_dev = priv->indio_dev;
	struct ev3_pru_tacho_msg msg = { .type = EV3_PRU_TACHO_MSG_DATA_ADDR };
	struct ev3_pru_motors __iomem *motors;
	struct iio_sw_trigger *trigger;
	int ret;

	ret = rpmsg_send(priv->rpdev->ept, &msg, sizeof(msg));
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to send request to PRU\n");

	if (!wait_for_completion_timeout(&priv->completion, HZ))
		return dev_err_probe(dev, -ETIMEDOUT, "no response from PRU\n");

	priv->remote_data = devm_ioremap(dev, priv->last_value,
					 sizeof(*priv->remote_data));
	if (!priv->remote_data)
		return dev_err_probe(dev, -ENOMEM,
				     "failed to map PRU data at 0x%08x\n",
				     priv->last_value);

	memset_io(priv->remote_data, 0, sizeof(*priv->remote_data));

	motors = devm_ioremap(dev, priv->last_value + EV3_PRU_MOTORS_OFFSET, sizeof(*motors));
	if (!motors || devm_ev3_pru_motors_add(dev, motors))
		dev_warn(dev, "the firmware cannot regulate motors, Linux does it\n");

	ret = devm_iio_triggered_buffer_setup(dev, indio_dev, NULL,
					      ev3_pru_tacho_trigger_handler, NULL);
	if (ret)
		return dev_err_probe(dev, ret, "failed to setup triggered buffer\n");

	/*
	 * Hack to create continuous polling mode. The motor driver starts the
	 * buffer as soon as the device shows up, so the trigger comes first.
	 */
	trigger = iio_sw_trigger_create("hrtimer", dev_name(dev));
	if (IS_ERR(trigger))
		return dev_err_probe(dev, PTR_ERR(trigger), "failed to create trigger\n");
	ret = devm_add_action_or_reset(dev, ev3_tacho_destroy_trigger, trigger);
	if (ret)
		return ret;
	ret = iio_trigger_set_immutable(indio_dev, trigger->trigger);
	if (ret)
		return ret;

	ret = devm_iio_device_register(dev, indio_dev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register iio device\n");

	return 0;
}

static void ev3_tacho_rpmsg_init_work(struct work_struct *work)
{
	struct ev3_tacho_rpmsg_data *priv =
		container_of(work, struct ev3_tacho_rpmsg_data, init_work);

	if (!ev3_tacho_setup(priv))
		schedule_delayed_work(&priv->led_work, 0);
}

static int ev3_tacho_rpmsg_probe(struct rpmsg_device *rpdev)
{
	struct device *dev = &rpdev->dev;
	struct iio_dev *indio_dev;
	struct ev3_tacho_rpmsg_data *priv;

	if (!dev_of_node(dev)) {
		struct device_node *np = of_find_compatible_node(NULL, NULL, "ev3dev,ev3-pru-tacho");
		if (np) {
			device_set_node(dev, of_fwnode_handle(np));
			of_node_put(np);
		}
	}

	indio_dev = devm_iio_device_alloc(dev, sizeof(*priv));
	if (!indio_dev)
		return -ENOMEM;

	priv = iio_priv(indio_dev);
	priv->indio_dev = indio_dev;
	priv->rpdev = rpdev;

	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->name = "ev3-tacho";
	indio_dev->info = &ev3_pru_tacho_iio_info;
	indio_dev->channels = ev3_tacho_rpmsg_channels;
	indio_dev->num_channels = ARRAY_SIZE(ev3_tacho_rpmsg_channels);
	if (dev_fwnode(dev))
		device_set_node(&indio_dev->dev, dev_fwnode(dev));

	init_completion(&priv->completion);
	INIT_WORK(&priv->init_work, ev3_tacho_rpmsg_init_work);
	INIT_DELAYED_WORK(&priv->led_work, ev3_pru_led_work);

	dev_set_drvdata(dev, priv);

	/* Handshake with PRU asynchronously to avoid blocking RPMsg RX thread */
	schedule_work(&priv->init_work);

	return 0;
}

static void ev3_tacho_rpmsg_remove(struct rpmsg_device *rpdev)
{
	struct ev3_tacho_rpmsg_data *priv = dev_get_drvdata(&rpdev->dev);

	/* everything else is released by devm */
	cancel_work_sync(&priv->init_work);
	cancel_delayed_work_sync(&priv->led_work);
}

static const struct rpmsg_device_id ev3_tacho_rpmsg_id_table[] = {
	{ .name	= "ev3-tacho-rpmsg" },
	{ },
};
MODULE_DEVICE_TABLE(rpmsg, ev3_tacho_rpmsg_id_table);

static const struct of_device_id ev3_tacho_of_id_table[] = {
	{ .compatible = "ev3dev,ev3-pru-tacho" },
	{ },
};
MODULE_DEVICE_TABLE(of, ev3_tacho_of_id_table);

static struct rpmsg_driver ev3_tacho_rpmsg_client = {
	.drv.name		= KBUILD_MODNAME,
	.drv.of_match_table	= ev3_tacho_of_id_table,
	.id_table		= ev3_tacho_rpmsg_id_table,
	.probe			= ev3_tacho_rpmsg_probe,
	.callback		= ev3_tacho_rpmsg_cb,
	.remove			= ev3_tacho_rpmsg_remove,
};
module_rpmsg_driver(ev3_tacho_rpmsg_client);

MODULE_DESCRIPTION("PRU driver for LEGO MINDSTORMS EV3");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL v2");
MODULE_ALIAS("rpmsg:ev3-tacho-rpmsg");
