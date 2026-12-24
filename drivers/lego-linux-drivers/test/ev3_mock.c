// SPDX-License-Identifier: GPL-2.0-only
/*
 * Simulated LEGO MINDSTORMS EV3 peripherals
 *
 * Provides the GPIO, PWM, ADC and tacho counter that the EV3 port, motor and
 * sound drivers consume, so that they can be exercised in an emulator. One
 * motor is simulated: its speed follows the PWM duty cycle and the direction
 * pins. Never enable this for the real brick.
 */

#include <linux/gpio/driver.h>
#include <linux/hrtimer.h>
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/sw_trigger.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/pwm.h>

#define EV3_PRU_MOTOR_CODE
#include "../ev3/ev3_pru_motors.h"
#include "../sensors/nxt_i2c_sensor.h"

#define MOCK_NUM_GPIO	32
#define MOCK_NUM_PWM	2
#define MOCK_NUM_ADC	6

/* wiring of the simulated motor */
#define MOCK_MOTOR_PIN1	16
#define MOCK_MOTOR_PIN2	17
#define MOCK_MOTOR_PWM	0

/* wiring of the simulated I2C sensor on the input port */
#define MOCK_SDA	3
#define MOCK_SCL	5

/* tacho counts (4x decoding) per second at 100% duty cycle */
#define MOCK_MOTOR_MAX_SPEED	2100

struct mock_ev3 {
	struct gpio_chip gpio;
	unsigned long dir_out;
	unsigned long out;
	unsigned long pull;
	struct pwm_state pwm[MOCK_NUM_PWM];
	unsigned long pwm_updates;
	u16 adc_mv[MOCK_NUM_ADC];
	s64 position_micro;	/* 1/2^20 count */
	s32 speed_fine;		/* 1/1024 count per second */
	s32 speed;
	bool blocked;

	struct hrtimer motor_timer;
	raw_spinlock_t motor_lock;
	ktime_t simulated;
	u32 time;
	u32 ring_position[EV3_PRU_MOTOR_RING];
	u32 ring_time[EV3_PRU_MOTOR_RING];
	u32 ring_head;
	struct ev3_pru_motors pru;	/* memory shared with the PRU */
	struct ev3_pru_motor pru_motor;
	int pru_power;			/* -1: the PWM belongs to Linux */
	unsigned int pru_commands;
	bool pru_dead;

	ktime_t sampled;
	unsigned int samples;
	unsigned int lost_ms;		/* the emulator stood still, see mock_tacho_trigger_handler() */
};

/*
 * An NXT sensor that follows the two wires. Like the ultrasonic sensor, it does
 * not understand a repeated start.
 */
struct mock_i2c {
	u8 addr;		/* 0 = not connected */
	u8 regs[256];
	u8 reg;
	u8 shift;
	unsigned int bits;	/* clocks since the start or the last byte */
	enum { MOCK_I2C_IDLE, MOCK_I2C_ADDR, MOCK_I2C_REG, MOCK_I2C_WRITE, MOCK_I2C_READ } state;
	bool ready;		/* a stop came before the next start */
	bool pull_low;		/* the sensor holds the data line */
	bool scl, sda;
	unsigned long starts, bad;
	ktime_t rise;
	s64 shortest_us;	/* the shortest clock */
};

struct mock_iio {
	struct mock_ev3 *mock;
};

static struct mock_ev3 *mock_ev3;
static struct mock_i2c mock_i2c;
static DEFINE_SPINLOCK(mock_i2c_lock);

/* I2C sensor */

static void mock_i2c_rise(struct mock_i2c *s, bool sda)
{
	ktime_t now = ktime_get();

	if (s->state != MOCK_I2C_IDLE && s->rise)
		s->shortest_us = min(s->shortest_us, ktime_us_delta(now, s->rise));
	s->rise = now;

	if (s->state == MOCK_I2C_IDLE)
		return;
	if (s->bits < 8) {
		if (s->state != MOCK_I2C_READ)
			s->shift = s->shift << 1 | sda;
	} else if (s->state == MOCK_I2C_READ && sda) {
		s->state = MOCK_I2C_IDLE;	/* the last byte was read */
	}
	s->bits++;
}

static void mock_i2c_fall(struct mock_i2c *s)
{
	bool mine;

	s->pull_low = false;
	if (s->state == MOCK_I2C_IDLE)
		return;

	if (s->bits == 8 && s->state != MOCK_I2C_READ) {
		/* a whole byte came, acknowledge it */
		if (s->state == MOCK_I2C_ADDR) {
			mine = s->addr && s->shift >> 1 == s->addr;
			if (!mine) {
				s->state = MOCK_I2C_IDLE;
				return;
			}
		} else if (s->state == MOCK_I2C_REG) {
			s->reg = s->shift;
		} else {
			s->regs[s->reg++] = s->shift;
		}
		s->pull_low = true;
		return;
	}
	if (s->bits == 9) {
		s->bits = 0;
		if (s->state == MOCK_I2C_ADDR)
			s->state = s->shift & 1 ? MOCK_I2C_READ : MOCK_I2C_REG;
		else if (s->state == MOCK_I2C_REG)
			s->state = MOCK_I2C_WRITE;
		else if (s->state == MOCK_I2C_READ)
			s->reg++;
	}
	if (s->state == MOCK_I2C_READ && s->bits < 8)
		s->pull_low = !(s->regs[s->reg] & BIT(7 - s->bits));
}

/* called after every change of the lines */
static void mock_i2c_update(struct mock_ev3 *mock)
{
	struct mock_i2c *s = &mock_i2c;
	bool scl, sda;

	guard(spinlock_irqsave)(&mock_i2c_lock);

	if (!s->addr)
		return;
	scl = test_bit(MOCK_SCL, &mock->out);
	sda = !(test_bit(MOCK_SDA, &mock->dir_out) && !test_bit(MOCK_SDA, &mock->out)) &&
	      !s->pull_low;

	if (scl && s->scl && sda != s->sda) {
		if (sda) {			/* stop */
			s->state = MOCK_I2C_IDLE;
			s->ready = true;
		} else if (s->ready) {		/* start */
			s->state = MOCK_I2C_ADDR;
			s->bits = 0;
			s->rise = 0;
			s->starts++;
			s->ready = false;
		} else {
			s->state = MOCK_I2C_IDLE;
			s->bad++;
		}
	} else if (scl && !s->scl) {
		mock_i2c_rise(s, sda);
	} else if (!scl && s->scl) {
		mock_i2c_fall(s);
	}
	s->scl = scl;
	s->sda = !(test_bit(MOCK_SDA, &mock->dir_out) && !test_bit(MOCK_SDA, &mock->out)) &&
		 !s->pull_low;
}

/* GPIO */

static int mock_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct mock_ev3 *mock = gpiochip_get_data(gc);

	return test_bit(offset, &mock->dir_out) ? GPIO_LINE_DIRECTION_OUT :
						  GPIO_LINE_DIRECTION_IN;
}

static int mock_gpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct mock_ev3 *mock = gpiochip_get_data(gc);

	clear_bit(offset, &mock->dir_out);
	mock_i2c_update(mock);

	return 0;
}

static int mock_gpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct mock_ev3 *mock = gpiochip_get_data(gc);

	assign_bit(offset, &mock->out, value);
	mock_i2c_update(mock);

	return 0;
}

static int mock_gpio_direction_output(struct gpio_chip *gc, unsigned int offset,
				      int value)
{
	struct mock_ev3 *mock = gpiochip_get_data(gc);

	assign_bit(offset, &mock->out, value);
	set_bit(offset, &mock->dir_out);
	mock_i2c_update(mock);

	return 0;
}

static bool mock_gpio_level(struct mock_ev3 *mock, unsigned int offset)
{
	if (offset == MOCK_SDA && READ_ONCE(mock_i2c.pull_low))
		return false;
	return test_bit(offset, test_bit(offset, &mock->dir_out) ? &mock->out :
								   &mock->pull);
}

static int mock_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	return mock_gpio_level(gpiochip_get_data(gc), offset);
}

/* PWM */

static int mock_pwm_apply(struct pwm_chip *chip, struct pwm_device *pwm,
			  const struct pwm_state *state)
{
	mock_ev3->pwm[pwm->hwpwm] = *state;
	if (pwm->hwpwm != MOCK_MOTOR_PWM)
		mock_ev3->pwm_updates++;

	return 0;
}

static const struct pwm_ops mock_pwm_ops = {
	.apply = mock_pwm_apply,
};

/* ADC */

#define MOCK_ADC_CHANNEL(n) {				\
	.type = IIO_VOLTAGE,				\
	.indexed = 1,					\
	.channel = (n),					\
	.scan_index = (n),				\
	.scan_type = {					\
		.sign = 'u',				\
		.realbits = 12,				\
		.storagebits = 16,			\
	},						\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),	\
}

static const struct iio_chan_spec mock_adc_channels[] = {
	MOCK_ADC_CHANNEL(0),
	MOCK_ADC_CHANNEL(1),
	MOCK_ADC_CHANNEL(2),
	MOCK_ADC_CHANNEL(3),
	MOCK_ADC_CHANNEL(4),
	MOCK_ADC_CHANNEL(5),
};

static u16 mock_adc_raw(struct mock_ev3 *mock, unsigned int channel)
{
	return min(DIV_ROUND_UP(READ_ONCE(mock->adc_mv[channel]) * 4096, 5002), 4095);
}

static irqreturn_t mock_adc_trigger_handler(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct mock_iio *st = iio_priv(indio_dev);
	u16 buffer[8] __aligned(8) = { };
	unsigned int bit, i = 0;

	for_each_set_bit(bit, indio_dev->active_scan_mask, MOCK_NUM_ADC)
		buffer[i++] = mock_adc_raw(st->mock, bit);
	iio_push_to_buffers(indio_dev, buffer);
	iio_trigger_notify_done(indio_dev->trig);

	return IRQ_HANDLED;
}

static int mock_adc_read_raw(struct iio_dev *indio_dev,
			     const struct iio_chan_spec *chan,
			     int *val, int *val2, long mask)
{
	struct mock_iio *st = iio_priv(indio_dev);

	/* the battery driver wants mV */
	*val = chan->channel >= 4 ? READ_ONCE(st->mock->adc_mv[chan->channel]) :
				    mock_adc_raw(st->mock, chan->channel);

	return IIO_VAL_INT;
}

static const struct iio_info mock_adc_info = {
	.read_raw = mock_adc_read_raw,
};

/* tacho */

#define MOCK_TACHO_CHANNEL(_type, n) {			\
	.type = (_type),				\
	.indexed = 1,					\
	.channel = 0,					\
	.scan_index = (n),				\
	.scan_type = {					\
		.sign = 's',				\
		.realbits = 32,				\
		.storagebits = 32,			\
	},						\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),	\
}

static const struct iio_chan_spec mock_tacho_channels[] = {
	MOCK_TACHO_CHANNEL(IIO_COUNT, 0),
	MOCK_TACHO_CHANNEL(IIO_VELOCITY, 1),
};

/*
 * The motor and the PRU, every millisecond. The regulation is the same code as in the
 * firmware. In an emulator the timer is often late, then more steps are done at once.
 */
static void mock_ring_add(struct mock_ev3 *mock, s32 position, u32 time)
{
	mock->ring_head = (mock->ring_head + 1) % EV3_PRU_MOTOR_RING;
	mock->ring_position[mock->ring_head] = position;
	mock->ring_time[mock->ring_head] = time;
}

static void mock_pru_step(struct mock_ev3 *mock)
{
	struct ev3_pru_motors *shared = &mock->pru;
	struct ev3_pru_motor *m = &mock->pru_motor;
	u32 old = m->cmd.seq, power = 0;
	int i;

	if (mock->pru_dead)
		return;
	for (i = 1; i < EV3_PRU_MOTOR_NUM; i++)
		shared->state[i].ack = shared->cmd[i].seq;

	if (READ_ONCE(shared->cmd[0].seq) != old)
		ev3_pru_motor_take(m, &shared->cmd[0]);
	if (m->cmd.seq != old) {
		mock->pru_commands++;
	} else {
		m->cmd.ref += m->cmd.step;
		if (m->age < EV3_PRU_MOTOR_TIMEOUT && ++m->age == EV3_PRU_MOTOR_TIMEOUT &&
		    m->cmd.direction)
			shared->late++;
	}
	if (m->cmd.direction)
		power = ev3_pru_motor_step(m, mock->ring_position[mock->ring_head],
				ev3_pru_motor_speed(mock->ring_position, mock->ring_time,
						    mock->ring_head, mock->time));
	mock->pru_power = m->cmd.direction ? power : -1;
	shared->state[0].power = m->cmd.direction < 0 ? -(int)power : (int)power;
	WRITE_ONCE(shared->state[0].ack, m->cmd.seq);
}

static void mock_motor_step(struct mock_ev3 *mock)
{
	struct pwm_state *pwm = &mock->pwm[MOCK_MOTOR_PWM];
	bool pin1_in = !test_bit(MOCK_MOTOR_PIN1, &mock->dir_out);
	bool pin2_in = !test_bit(MOCK_MOTOR_PIN2, &mock->dir_out);
	bool pin1 = test_bit(MOCK_MOTOR_PIN1, &mock->out);
	bool pin2 = test_bit(MOCK_MOTOR_PIN2, &mock->out);
	int target = 0, time = 80, steps, i;
	s64 start = mock->position_micro, moved;
	s32 before = start >> 20, after;

	/* the last one who has written it: the PRU or the PWM driver */
	if (mock->pru_power >= 0)
		target = MOCK_MOTOR_MAX_SPEED * (mock->pru_power >> 6) >> 10;
	else if (pwm->period)
		target = MOCK_MOTOR_MAX_SPEED *
			 (int)pwm_get_relative_duty_cycle(pwm, 1000) / 1000;

	if (!pin1_in && pin1 && pin2_in)
		;				/* forward */
	else if (!pin2_in && pin2 && pin1_in)
		target = -target;		/* reverse */
	else if (pin1 && pin2)
		target = 0, time = 40;		/* brake */
	else
		target = 0, time = 155;		/* coast */

	mock->speed_fine += (target * 1024 - mock->speed_fine) / time;
	if (mock->blocked)
		mock->speed_fine = 0;
	mock->speed = mock->speed_fine / 1024;
	/* counts per second / 1024 -> 1/2^20 count in 1 ms */
	mock->position_micro += (s64)mock->speed_fine * 1049 / 1024;
	after = mock->position_micro >> 20;
	moved = mock->position_micro - start;

	steps = abs(after - before);
	/* the PRU knows exactly when every count came, it calculates the speed from that */
	for (i = 1; i <= steps; i++) {
		s64 edge = (s64)(after > before ? before + i : before + 1 - i) << 20;

		mock_ring_add(mock, before + (after > before ? i : -i),
			      mock->time + (u32)div64_s64((edge - start) * EV3_PRU_MOTOR_TICK, moved));
	}
	mock->time += EV3_PRU_MOTOR_TICK;
	if (!steps && mock->time - mock->ring_time[mock->ring_head] > 50 * EV3_PRU_MOTOR_TICK)
		mock_ring_add(mock, after, mock->time);
}

/* An encoder always shows the present position, so also a reader needs all steps until now. */
static void mock_motor_run(struct mock_ev3 *mock)
{
	unsigned long flags;
	s64 steps;

	raw_spin_lock_irqsave(&mock->motor_lock, flags);
	steps = ktime_ms_delta(ktime_get(), mock->simulated);
	mock->simulated = ktime_add_ms(mock->simulated, steps);
	for (steps = min(steps, 100); steps > 0; steps--) {
		mock_pru_step(mock);
		mock_motor_step(mock);
	}
	raw_spin_unlock_irqrestore(&mock->motor_lock, flags);
}

static enum hrtimer_restart mock_motor_timer(struct hrtimer *timer)
{
	mock_motor_run(container_of(timer, struct mock_ev3, motor_timer));
	hrtimer_forward_now(timer, ms_to_ktime(1));

	return HRTIMER_RESTART;
}

static irqreturn_t mock_tacho_trigger_handler(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct mock_iio *st = iio_priv(indio_dev);
	s32 buffer[4] __aligned(8) = { };
	unsigned int bit, i = 0;
	ktime_t now = ktime_get();
	s64 gap = ktime_ms_delta(now, st->mock->sampled);

	/* the regulator does not make up for more than 50 ms without any time */
	if (gap > 50)
		st->mock->lost_ms += gap - 50;
	st->mock->sampled = now;
	/* the simulation runs only when there is a motor */
	if (!st->mock->samples++)
		hrtimer_start(&st->mock->motor_timer, ms_to_ktime(1), HRTIMER_MODE_REL_HARD);
	mock_motor_run(st->mock);

	for_each_set_bit(bit, indio_dev->active_scan_mask, 2)
		buffer[i++] = bit ? st->mock->speed :
				    (s32)(st->mock->position_micro >> 20);
	iio_push_to_buffers(indio_dev, buffer);
	iio_trigger_notify_done(indio_dev->trig);

	return IRQ_HANDLED;
}

static int mock_tacho_read_raw(struct iio_dev *indio_dev,
			       const struct iio_chan_spec *chan,
			       int *val, int *val2, long mask)
{
	struct mock_iio *st = iio_priv(indio_dev);

	*val = chan->scan_index ? st->mock->speed :
				  (s32)(st->mock->position_micro >> 20);

	return IIO_VAL_INT;
}

static const struct iio_info mock_tacho_info = {
	.read_raw = mock_tacho_read_raw,
};

static int mock_iio_register(struct platform_device *pdev, const char *name,
			     const struct iio_chan_spec *channels, int num,
			     const struct iio_info *info, irq_handler_t handler)
{
	struct device *dev = &pdev->dev;
	struct fwnode_handle *fwnode;
	struct iio_sw_trigger *trigger;
	struct iio_dev *indio_dev;
	struct mock_iio *st;
	int err;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*st));
	if (!indio_dev)
		return -ENOMEM;

	st = iio_priv(indio_dev);
	st->mock = mock_ev3;
	indio_dev->name = name;
	indio_dev->info = info;
	indio_dev->channels = channels;
	indio_dev->num_channels = num;
	indio_dev->modes = INDIO_DIRECT_MODE;
	fwnode = device_get_named_child_node(dev, name);
	if (!fwnode)
		return -ENODEV;
	device_set_node(&indio_dev->dev, fwnode);

	err = devm_iio_triggered_buffer_setup(dev, indio_dev, NULL, handler, NULL);
	if (err)
		return err;

	trigger = iio_sw_trigger_create("hrtimer", name);
	if (IS_ERR(trigger))
		return dev_err_probe(dev, -EPROBE_DEFER, "no hrtimer trigger\n");
	err = iio_trigger_set_immutable(indio_dev, trigger->trigger);
	if (err)
		return err;

	return devm_iio_device_register(dev, indio_dev);
}

/* control files: "<index> <value>" */

static ssize_t pull_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t count)
{
	unsigned int line, value;

	if (sscanf(buf, "%u %u", &line, &value) != 2 || line >= MOCK_NUM_GPIO)
		return -EINVAL;
	assign_bit(line, &mock_ev3->pull, value);

	return count;
}
static DEVICE_ATTR_WO(pull);

static ssize_t adc_mv_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count)
{
	unsigned int channel, value;

	if (sscanf(buf, "%u %u", &channel, &value) != 2 || channel >= MOCK_NUM_ADC)
		return -EINVAL;
	WRITE_ONCE(mock_ev3->adc_mv[channel], value);

	return count;
}
static DEVICE_ATTR_WO(adc_mv);

static ssize_t blocked_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	return kstrtobool(buf, &mock_ev3->blocked) ?: count;
}
static DEVICE_ATTR_WO(blocked);

/* "0" kills the PRU, "1" starts it again; reads: commands, stops because of no commands, power, samples, ms lost */
static ssize_t pru_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	bool runs;
	int err = kstrtobool(buf, &runs);

	mock_ev3->pru_dead = !runs;

	return err ?: count;
}

static ssize_t pru_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u %u %d %u %u\n", mock_ev3->pru_commands,
			  mock_ev3->pru.late, mock_ev3->pru_power,
			  mock_ev3->samples, mock_ev3->lost_ms);
}
static DEVICE_ATTR_RW(pru);

static ssize_t pwm_updates_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%lu\n", mock_ev3->pwm_updates);
}
static DEVICE_ATTR_RO(pwm_updates);

static ssize_t speaker_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	return sysfs_emit(buf, "%llu %llu\n", mock_ev3->pwm[1].duty_cycle,
			  mock_ev3->pwm[1].period);
}
static DEVICE_ATTR_RO(speaker);

/* "<address>" connects a new sensor, "<register> <byte>..." sets its memory */
static ssize_t i2c_sensor_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	unsigned int value[17];
	int n, i;

	n = sscanf(buf, "%i %i %i %i %i %i %i %i %i %i %i %i %i %i %i %i %i",
		   value, value + 1, value + 2, value + 3, value + 4, value + 5,
		   value + 6, value + 7, value + 8, value + 9, value + 10,
		   value + 11, value + 12, value + 13, value + 14, value + 15,
		   value + 16);
	if (n < 1)
		return -EINVAL;

	guard(spinlock_irqsave)(&mock_i2c_lock);
	if (n == 1) {
		memset(&mock_i2c, 0, sizeof(mock_i2c));
		mock_i2c.addr = value[0];
		mock_i2c.scl = mock_i2c.sda = mock_i2c.ready = true;
		mock_i2c.shortest_us = S64_MAX;
	}
	for (i = 1; i < n; i++)
		mock_i2c.regs[(value[0] + i - 1) & 0xff] = value[i];

	return count;
}

static ssize_t i2c_sensor_show(struct device *dev, struct device_attribute *attr,
			       char *buf)
{
	return sysfs_emit(buf, "%lu %lu %lld\n", mock_i2c.starts, mock_i2c.bad,
			  mock_i2c.shortest_us);
}
static DEVICE_ATTR_RW(i2c_sensor);

static ssize_t i2c_known_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	int i, len = 0;

	for (i = 0; i < NUM_NXT_I2C_SENSORS; i++)
		len += sysfs_emit_at(buf, len, "%s|%s|%s\n", nxt_i2c_sensor_defs[i].name,
				     nxt_i2c_sensor_defs[i].vendor_id,
				     nxt_i2c_sensor_defs[i].product_id);

	return len;
}
static DEVICE_ATTR_RO(i2c_known);

static struct attribute *mock_attrs[] = {
	&dev_attr_i2c_sensor.attr,
	&dev_attr_i2c_known.attr,
	&dev_attr_pull.attr,
	&dev_attr_adc_mv.attr,
	&dev_attr_blocked.attr,
	&dev_attr_pru.attr,
	&dev_attr_pwm_updates.attr,
	&dev_attr_speaker.attr,
	NULL
};
ATTRIBUTE_GROUPS(mock);

static int mock_ev3_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct pwm_chip *chip;
	int err;

	if (!mock_ev3) {
		mock_ev3 = devm_kzalloc(dev, sizeof(*mock_ev3), GFP_KERNEL);
		if (!mock_ev3)
			return -ENOMEM;
	}

	mock_ev3->pru_power = -1;
	mock_ev3->pru.magic = EV3_PRU_MOTOR_MAGIC;
	err = devm_ev3_pru_motors_add(dev, (struct ev3_pru_motors __iomem *)&mock_ev3->pru);
	if (err)
		return err;
	raw_spin_lock_init(&mock_ev3->motor_lock);
	hrtimer_setup(&mock_ev3->motor_timer, mock_motor_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_HARD);

	/* nothing connected: pull-ups high, pin 6 of the input port low */
	mock_ev3->pull = ~BIT(3);
	mock_ev3->adc_mv[0] = 5000;
	mock_ev3->adc_mv[2] = 2500;

	mock_ev3->gpio.label = "ev3-mock";
	mock_ev3->gpio.parent = dev;
	mock_ev3->gpio.owner = THIS_MODULE;
	mock_ev3->gpio.base = -1;
	mock_ev3->gpio.ngpio = MOCK_NUM_GPIO;
	mock_ev3->gpio.get_direction = mock_gpio_get_direction;
	mock_ev3->gpio.direction_input = mock_gpio_direction_input;
	mock_ev3->gpio.direction_output = mock_gpio_direction_output;
	mock_ev3->gpio.get = mock_gpio_get;
	mock_ev3->gpio.set = mock_gpio_set;
	err = devm_gpiochip_add_data(dev, &mock_ev3->gpio, mock_ev3);
	if (err)
		return err;

	chip = devm_pwmchip_alloc(dev, MOCK_NUM_PWM, 0);
	if (IS_ERR(chip))
		return PTR_ERR(chip);
	chip->ops = &mock_pwm_ops;
	chip->atomic = true;
	err = devm_pwmchip_add(dev, chip);
	if (err)
		return err;

	err = mock_iio_register(pdev, "adc", mock_adc_channels,
				ARRAY_SIZE(mock_adc_channels), &mock_adc_info,
				mock_adc_trigger_handler);
	if (err)
		return err;

	return mock_iio_register(pdev, "tacho", mock_tacho_channels,
				 ARRAY_SIZE(mock_tacho_channels),
				 &mock_tacho_info, mock_tacho_trigger_handler);
}

static const struct of_device_id mock_ev3_of_match[] = {
	{ .compatible = "ev3dev,mock-ev3" },
	{ }
};

static struct platform_driver mock_ev3_driver = {
	.probe = mock_ev3_probe,
	.driver = {
		.name = "ev3-mock",
		.of_match_table = mock_ev3_of_match,
		.dev_groups = mock_groups,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(mock_ev3_driver);

MODULE_DESCRIPTION("Simulated EV3 peripherals for driver tests");
MODULE_LICENSE("GPL");
