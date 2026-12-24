// SPDX-License-Identifier: GPL-2.0-only
/*
 * I2C bus of the EV3 input ports
 *
 * Copyright (C) 2026 the BRICKED developers
 *
 * The clock is on pin 5, driven through the buffer that UART sensors use too, so
 * a sensor cannot stretch it. The data is on pin 6, where only the weak pull-up
 * of the sensor makes the line high.
 *
 * NXT sensors are not quite I2C: the bus runs at 9600 Hz and the ultrasonic
 * sensor does not understand a repeated start. Like the NXT brick, the driver
 * sends a stop and one more clock before it starts to read.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/slab.h>

#include "ev3_i2c.h"

struct ev3_i2c {
	struct i2c_adapter adap;
	struct gpio_desc *scl;
	struct gpio_desc *sda;
	bool enabled;		/* changed only with the bus locked */
};

/* a half of a clock at 9600 Hz; a longer one does not matter */
static void ev3_i2c_delay(void)
{
	usleep_range(50, 65);
}

static void ev3_i2c_sda(struct ev3_i2c *bus, bool high)
{
	if (high)
		gpiod_direction_input(bus->sda);
	else
		gpiod_direction_output(bus->sda, 0);
}

static void ev3_i2c_scl(struct ev3_i2c *bus, bool high)
{
	gpiod_set_value(bus->scl, high);
	ev3_i2c_delay();
}

/* starts and ends with a low clock */
static bool ev3_i2c_bit(struct ev3_i2c *bus, bool high)
{
	bool value;

	ev3_i2c_sda(bus, high);
	ev3_i2c_delay();
	ev3_i2c_scl(bus, true);
	value = gpiod_get_value(bus->sda);
	ev3_i2c_scl(bus, false);

	return value;
}

static void ev3_i2c_start(struct ev3_i2c *bus)
{
	ev3_i2c_sda(bus, false);
	ev3_i2c_delay();
	ev3_i2c_scl(bus, false);
}

static void ev3_i2c_stop(struct ev3_i2c *bus)
{
	ev3_i2c_sda(bus, false);
	ev3_i2c_delay();
	ev3_i2c_scl(bus, true);
	ev3_i2c_sda(bus, true);
	ev3_i2c_delay();
}

/* returns true when the sensor acknowledged the byte */
static bool ev3_i2c_write(struct ev3_i2c *bus, u8 byte)
{
	int i;

	for (i = 7; i >= 0; i--)
		ev3_i2c_bit(bus, byte & BIT(i));

	return !ev3_i2c_bit(bus, true);
}

static u8 ev3_i2c_read(struct ev3_i2c *bus, bool ack)
{
	u8 byte = 0;
	int i;

	for (i = 0; i < 8; i++)
		byte = byte << 1 | ev3_i2c_bit(bus, true);
	ev3_i2c_bit(bus, !ack);

	return byte;
}

static int ev3_i2c_message(struct ev3_i2c *bus, struct i2c_msg *msg)
{
	int i;

	if (!ev3_i2c_write(bus, i2c_8bit_addr_from_msg(msg)))
		return -ENXIO;

	for (i = 0; i < msg->len; i++) {
		if (msg->flags & I2C_M_RD) {
			msg->buf[i] = ev3_i2c_read(bus, i < msg->len - 1 ||
						   msg->flags & I2C_M_RECV_LEN);
			if (!i && msg->flags & I2C_M_RECV_LEN) {
				if (!msg->buf[0] || msg->buf[0] > I2C_SMBUS_BLOCK_MAX) {
					ev3_i2c_read(bus, false);
					return -EPROTO;
				}
				msg->len += msg->buf[0];
				msg->flags &= ~I2C_M_RECV_LEN;
			}
		} else if (!ev3_i2c_write(bus, msg->buf[i])) {
			return -EIO;
		}
	}

	return 0;
}

static int ev3_i2c_xfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num)
{
	struct ev3_i2c *bus = i2c_get_adapdata(adap);
	int i, err = 0;

	if (!bus->enabled)
		return -ENODEV;

	/* nothing holds the line up when there is no sensor */
	if (!gpiod_get_value(bus->sda))
		return -ENXIO;

	for (i = 0; i < num && !err; i++) {
		if (i) {	/* see the top of this file */
			ev3_i2c_scl(bus, false);
			ev3_i2c_scl(bus, true);
		}
		ev3_i2c_start(bus);
		err = ev3_i2c_message(bus, &msgs[i]);
		ev3_i2c_stop(bus);
	}

	return err ?: num;
}

static u32 ev3_i2c_functionality(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C | I2C_FUNC_SMBUS_EMUL | I2C_FUNC_SMBUS_READ_BLOCK_DATA;
}

static const struct i2c_algorithm ev3_i2c_algorithm = {
	.master_xfer	= ev3_i2c_xfer,
	.functionality	= ev3_i2c_functionality,
};

/**
 * ev3_i2c_enable - let the bus use the pins of the port, or stop that
 * @adap: the bus
 * @enable: false when something else than an I2C sensor is connected
 */
void ev3_i2c_enable(struct i2c_adapter *adap, bool enable)
{
	struct ev3_i2c *bus = i2c_get_adapdata(adap);

	i2c_lock_bus(adap, I2C_LOCK_ROOT_ADAPTER);
	bus->enabled = enable;
	if (enable) {
		gpiod_direction_output(bus->scl, 1);
		gpiod_direction_input(bus->sda);
	}
	i2c_unlock_bus(adap, I2C_LOCK_ROOT_ADAPTER);
}

/**
 * ev3_i2c_line_high - does something hold the data line up?
 * @adap: the bus
 *
 * The line changes while the bus is in use, which itself means that a sensor is
 * connected.
 */
bool ev3_i2c_line_high(struct i2c_adapter *adap)
{
	struct ev3_i2c *bus = i2c_get_adapdata(adap);
	bool high;

	if (!i2c_trylock_bus(adap, I2C_LOCK_ROOT_ADAPTER))
		return true;
	high = gpiod_get_value(bus->sda);
	i2c_unlock_bus(adap, I2C_LOCK_ROOT_ADAPTER);

	return high;
}

static void ev3_i2c_del(void *adap)
{
	i2c_del_adapter(adap);
}

/**
 * ev3_i2c_add - register the bus of an input port
 * @dev: the port
 * @nr: number of the bus, /dev/i2c-<nr>
 * @scl: output to pin 5 through the buffer
 * @sda: pin 6
 */
struct i2c_adapter *ev3_i2c_add(struct device *dev, int nr,
				struct gpio_desc *scl, struct gpio_desc *sda)
{
	struct ev3_i2c *bus;
	int err;

	bus = devm_kzalloc(dev, sizeof(*bus), GFP_KERNEL);
	if (!bus)
		return ERR_PTR(-ENOMEM);

	bus->scl = scl;
	bus->sda = sda;
	bus->adap.owner = THIS_MODULE;
	bus->adap.algo = &ev3_i2c_algorithm;
	bus->adap.dev.parent = dev;
	bus->adap.nr = nr;
	snprintf(bus->adap.name, sizeof(bus->adap.name), "%s", dev_name(dev));
	i2c_set_adapdata(&bus->adap, bus);

	err = i2c_add_numbered_adapter(&bus->adap);
	if (err)
		return ERR_PTR(err);
	err = devm_add_action_or_reset(dev, ev3_i2c_del, &bus->adap);
	if (err)
		return ERR_PTR(err);

	return &bus->adap;
}
