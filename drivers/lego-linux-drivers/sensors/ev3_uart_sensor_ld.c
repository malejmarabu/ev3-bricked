// SPDX-License-Identifier: GPL-2.0-only
/*
 * LEGO MINDSTORMS EV3 UART Sensor tty line discipline
 *
 * Copyright (C) 2014-2016,2018 David Lechner <david@lechnology.com>
 */

/**
 * DOC: userspace
 *
 * The ``ev3-uart-sensor-ld`` module is a tty `line discipline`_ that runs on
 * top of a tty. It listens for the information data that is sent from EV3/UART
 * sensors. When it receives valid data, it negotiates with the sensor, telling
 * the sensor to enter data sending mode.
 *
 * This line discipline has been assigned the number 29. To attach this line
 * discipline to a tty, run ``ldattach 29 /dev/tty<N>`` where ``<N>`` is the name
 * of the tty you want to connect to.
 *
 * .. note:: This driver `works with any tty`_, which means the sensor does not
 *    necessarily have to be plugged into one of the input ports on the EV3.
 *
 * EV3/UART sensors do not require individual driver implementations like other
 * types of sensors. Instead, all of the needed info to sent from the sensor in
 * a common format.  As a result, the name returned by the ``driver_name``
 * attribute may not be a real driver name. For well-known sensors (the LEGO
 * EV3 sensors and FatcatLab sensors) it will return a name like ``lego-ev3-color``.
 * For unknown sensors it returns ``ev3-uart-<N>``, where ``<N>`` is the type id
 * of the sensor.
 *
 * .. _line discipline: https://en.wikipedia.org/wiki/Line_discipline
 * .. _works with any tty: http://lechnology.com/2014/09/using-uart-sensors-on-any-linux/
 */

#include <linux/bitops.h>
#include <linux/cleanup.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/log2.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/tty.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include <lego.h>
#include <lego_port_class.h>
#include <lego_sensor_class.h>

#include "ev3_uart_sensor.h"

#ifndef N_LEGOEV3
#define N_LEGOEV3 29
#endif

#define EV3_UART_MAX_DATA_SIZE		32
/* extra bytes for: main command byte, INFO command byte, final checksum */
#define EV3_UART_MAX_MESSAGE_SIZE	(EV3_UART_MAX_DATA_SIZE + 3)

#define EV3_UART_MSG_TYPE_MASK		0xC0
#define EV3_UART_CMD_SIZE(byte)		(1 << (((byte) >> 3) & 0x7))
#define EV3_UART_MSG_CMD_MASK		0x07
#define EV3_UART_MAX_DATA_ERR		6

#define EV3_UART_TYPE_MAX		101
#define EV3_UART_TYPE_UNKNOWN		125
#define EV3_UART_SPEED_MIN		2400
#define EV3_UART_SPEED_MID		57600
#define EV3_UART_SPEED_MAX		460800
#define EV3_UART_MODE_MAX		7
#define EV3_UART_MODE_NAME_SIZE		11

#define EV3_UART_DATA_KEEP_ALIVE_TIMEOUT	100 /* msec */

#define EV3_UART_DEVICE_TYPE_NAME_SIZE		30
#define EV3_UART_UNITS_SIZE			4

enum ev3_uart_msg_type {
	EV3_UART_MSG_TYPE_SYS	= 0x00,
	EV3_UART_MSG_TYPE_CMD	= 0x40,
	EV3_UART_MSG_TYPE_INFO	= 0x80,
	EV3_UART_MSG_TYPE_DATA	= 0xC0,
};

enum ev3_uart_sys {
	EV3_UART_SYS_SYNC	= 0x0,
	EV3_UART_SYS_NACK	= 0x2,
	EV3_UART_SYS_ACK	= 0x4,
	EV3_UART_SYS_ESC	= 0x6,
};

enum ev3_uart_cmd {
	EV3_UART_CMD_TYPE	= 0x0,
	EV3_UART_CMD_MODES	= 0x1,
	EV3_UART_CMD_SPEED	= 0x2,
	EV3_UART_CMD_SELECT	= 0x3,
	EV3_UART_CMD_WRITE	= 0x4,
};

enum ev3_uart_info {
	EV3_UART_INFO_NAME	= 0x00,
	EV3_UART_INFO_RAW	= 0x01,
	EV3_UART_INFO_PCT	= 0x02,
	EV3_UART_INFO_SI	= 0x03,
	EV3_UART_INFO_UNITS	= 0x04,
	EV3_UART_INFO_FORMAT	= 0x80,
};

#define EV3_UART_INFO_BIT_CMD_TYPE	0
#define EV3_UART_INFO_BIT_CMD_MODES	1
#define EV3_UART_INFO_BIT_CMD_SPEED	2
#define EV3_UART_INFO_BIT_INFO_NAME	3
#define EV3_UART_INFO_BIT_INFO_RAW	4
#define EV3_UART_INFO_BIT_INFO_PCT	5
#define EV3_UART_INFO_BIT_INFO_SI	6
#define EV3_UART_INFO_BIT_INFO_UNITS	7
#define EV3_UART_INFO_BIT_INFO_FORMAT	8

enum ev3_uart_data_type {
	EV3_UART_DATA_8		= 0x00,
	EV3_UART_DATA_16	= 0x01,
	EV3_UART_DATA_32	= 0x02,
	EV3_UART_DATA_FLOAT	= 0x03,
};

enum ev3_uart_info_flags {
	EV3_UART_INFO_FLAG_CMD_TYPE	= BIT(EV3_UART_INFO_BIT_CMD_TYPE),
	EV3_UART_INFO_FLAG_CMD_MODES	= BIT(EV3_UART_INFO_BIT_CMD_MODES),
	EV3_UART_INFO_FLAG_CMD_SPEED	= BIT(EV3_UART_INFO_BIT_CMD_SPEED),
	EV3_UART_INFO_FLAG_INFO_NAME	= BIT(EV3_UART_INFO_BIT_INFO_NAME),
	EV3_UART_INFO_FLAG_INFO_RAW	= BIT(EV3_UART_INFO_BIT_INFO_RAW),
	EV3_UART_INFO_FLAG_INFO_PCT	= BIT(EV3_UART_INFO_BIT_INFO_PCT),
	EV3_UART_INFO_FLAG_INFO_SI	= BIT(EV3_UART_INFO_BIT_INFO_SI),
	EV3_UART_INFO_FLAG_INFO_UNITS	= BIT(EV3_UART_INFO_BIT_INFO_UNITS),
	EV3_UART_INFO_FLAG_INFO_FORMAT	= BIT(EV3_UART_INFO_BIT_INFO_FORMAT),
	EV3_UART_INFO_FLAG_ALL_INFO	= EV3_UART_INFO_FLAG_INFO_NAME
					| EV3_UART_INFO_FLAG_INFO_RAW
					| EV3_UART_INFO_FLAG_INFO_PCT
					| EV3_UART_INFO_FLAG_INFO_SI
					| EV3_UART_INFO_FLAG_INFO_UNITS
					| EV3_UART_INFO_FLAG_INFO_FORMAT,
	EV3_UART_INFO_FLAG_REQUIRED	= EV3_UART_INFO_FLAG_CMD_TYPE
					| EV3_UART_INFO_FLAG_CMD_MODES
					| EV3_UART_INFO_FLAG_INFO_NAME
					| EV3_UART_INFO_FLAG_INFO_FORMAT,
};

#define EV3_UART_TYPE_ID_COLOR		29
#define EV3_UART_TYPE_ID_ULTRASONIC	30
#define EV3_UART_TYPE_ID_GYRO		32
#define EV3_UART_TYPE_ID_INFRARED	33

enum ev3_uart_port_flag {
	/* Communications are synchronized with the sensor. */
	EV3_UART_PORT_SYNCED,
	/* All mode info has been received, only DATA messages follow. */
	EV3_UART_PORT_INFO_DONE,
	/* The baud rate is being changed, everything received is noise. */
	EV3_UART_PORT_SWITCHING,
	/* A good DATA message has been received since the last keep-alive. */
	EV3_UART_PORT_DATA_REC,
	/* Somebody waits for the sensor to confirm a mode change. */
	EV3_UART_PORT_MODE_PENDING,
	/* The line discipline is going away. */
	EV3_UART_PORT_CLOSING,
};

/**
 * struct ev3_uart_port_data - Discipline data for EV3 UART Sensor communication
 * @device_name: The name of the device/driver.
 * @tty: Pointer to the tty device that the sensor is connected to
 * @in_port: The input port device associated with this tty.
 * @sensor: The lego-sensor class structure for the sensor.
 * @connect_work: Acknowledges the mode info and switches to the fast baud rate.
 * @reset_work: Switches back to the slow baud rate to wait for a new handshake.
 * @keep_alive_work: Sends a NACK every 100 msec when a sensor is connected and
 *	watches that the sensor is alive.
 * @mode_lock: Serializes mode changes.
 * @mode_completion: Signaled when the sensor confirms that the mode was
 *	actually changed.
 * @mode_info: Array of information about each mode of the sensor
 * @requested_mode: Mode that was requested by user. Used to restore previous
 *	mode in case of a reconnect.
 * @type_id: Type id returned by the sensor
 * @new_mode: The mode requested by set_mode.
 * @raw_min: Min/max values are sent as float data types. This holds the value
 *	until we read the number of decimal places needed to convert this
 *	value to an integer.
 * @raw_max: See raw_min.
 * @pct_min: See raw_min.
 * @pct_max: See raw_min.
 * @si_min: See raw_min.
 * @si_max: See raw_min.
 * @new_baud_rate: Baud rate requested by the sensor.
 * @info_flags: Flags indicating what information has already been read
 *	from the sensor.
 * @msg: partial message from previous receive callback
 * @partial_msg_size: the size of the partial message
 * @last_err: Message to be printed in case of an error.
 * @num_data_err: Number of bad reads when receiving DATA messages.
 * @flags: See &enum ev3_uart_port_flag. Used by the receive callback and by the
 *	works at the same time, so only atomic bit operations are allowed.
 *
 * The receive callback runs in a workqueue. It must not wait for the sensor
 * because nothing can be received in the meantime. That is the job of the works.
 */
struct ev3_uart_port_data {
	char device_name[LEGO_NAME_SIZE + 1];
	struct tty_struct *tty;
	struct lego_port_device *in_port;
	struct lego_sensor_device sensor;
	struct work_struct connect_work;
	struct work_struct reset_work;
	struct delayed_work keep_alive_work;
	struct mutex mode_lock;
	struct completion mode_completion;
	struct lego_sensor_mode_info mode_info[EV3_UART_MODE_MAX + 1];
	u8 requested_mode;
	u8 type_id;
	u8 new_mode;
	u32 raw_min;
	u32 raw_max;
	u32 pct_min;
	u32 pct_max;
	u32 si_min;
	u32 si_max;
	speed_t new_baud_rate;
	unsigned long info_flags;
	u8 msg[EV3_UART_MAX_MESSAGE_SIZE];
	u8 partial_msg_size;
	const char *last_err;
	unsigned int num_data_err;
	unsigned long flags;
};

/* @size must be a power of 2 */
static u8 ev3_uart_set_msg_hdr(u8 type, unsigned int size, u8 cmd)
{
	return (type & EV3_UART_MSG_TYPE_MASK) | ilog2(size) << 3
		| (cmd & EV3_UART_MSG_CMD_MASK);
}

static const struct lego_sensor_mode_info ev3_uart_default_mode_info = {
	.raw_max = 1023,
	.pct_max = 100,
	.si_max = 1,
	.figures = 4,
};

static inline int ev3_uart_msg_size(u8 header)
{
	int size;

	if (!(header & EV3_UART_MSG_TYPE_MASK)) /* SYNC, NACK, ACK */
		return 1;

	size = EV3_UART_CMD_SIZE(header);
	size += 2; /* header and checksum */
	if ((header & EV3_UART_MSG_TYPE_MASK) == EV3_UART_MSG_TYPE_INFO)
		size++; /* extra command byte */

	return size;
}

static int ev3_uart_write_byte(struct tty_struct *tty, const u8 byte)
{
	int ret;

	set_bit(TTY_DO_WRITE_WAKEUP, &tty->flags);
	ret = tty_put_char(tty, byte);
	if (tty->ops->flush_chars)
		tty->ops->flush_chars(tty);

	return ret;
}

static bool ev3_uart_is_connected(struct ev3_uart_port_data *port)
{
	return test_bit(EV3_UART_PORT_SYNCED, &port->flags) &&
	       test_bit(EV3_UART_PORT_INFO_DONE, &port->flags) &&
	       !test_bit(EV3_UART_PORT_SWITCHING, &port->flags) &&
	       !test_bit(EV3_UART_PORT_CLOSING, &port->flags);
}

static int ev3_uart_set_mode(void *context, u8 mode)
{
	struct tty_struct *tty = context;
	struct ev3_uart_port_data *port;
	int retries, ret;
	u8 data[3];

	if (!tty)
		return -ENODEV;

	port = tty->disc_data;

	guard(mutex)(&port->mode_lock);

	if (!ev3_uart_is_connected(port))
		return -ENODEV;
	if (mode >= port->sensor.num_modes)
		return -EINVAL;

	data[0] = ev3_uart_set_msg_hdr(EV3_UART_MSG_TYPE_CMD,
				       ARRAY_SIZE(data) - 2,
				       EV3_UART_CMD_SELECT);
	data[1] = mode;
	data[2] = 0xFF ^ data[0] ^ data[1];

	reinit_completion(&port->mode_completion);
	port->new_mode = mode;
	/* pairs with test_and_clear_bit() in ev3_uart_receive_data() */
	smp_mb__before_atomic();
	set_bit(EV3_UART_PORT_MODE_PENDING, &port->flags);

	ret = -ETIMEDOUT;
	for (retries = 10; retries; retries--) {
		int written;

		set_bit(TTY_DO_WRITE_WAKEUP, &tty->flags);
		written = tty->ops->write(tty, data, ARRAY_SIZE(data));
		if (written < 0) {
			ret = written;
			break;
		}
		if (wait_for_completion_timeout(&port->mode_completion,
						msecs_to_jiffies(50))) {
			ret = 0;
			break;
		}
		if (!ev3_uart_is_connected(port)) {
			ret = -ENODEV;
			break;
		}
	}
	clear_bit(EV3_UART_PORT_MODE_PENDING, &port->flags);

	if (test_bit(EV3_UART_PORT_CLOSING, &port->flags))
		ret = -ENODEV;
	if (!ret)
		port->requested_mode = mode;

	return ret;
}

static ssize_t ev3_uart_direct_write(void *context, char *data, loff_t off,
				     size_t count)
{
	struct tty_struct *tty = context;
	u8 uart_data[EV3_UART_MAX_MESSAGE_SIZE];
	int size, i, err;

	if (off != 0 || count > EV3_UART_MAX_DATA_SIZE)
		return -EINVAL;
	if (count == 0)
		return count;
	memset(uart_data + 1, 0, EV3_UART_MAX_DATA_SIZE);
	memcpy(uart_data + 1, data, count);
	size = roundup_pow_of_two(count);
	uart_data[0] = ev3_uart_set_msg_hdr(EV3_UART_MSG_TYPE_CMD, size,
					    EV3_UART_CMD_WRITE);

	/* compute checksum */
	uart_data[size + 1] = 0xFF;
	for (i = 0; i <= size; i++)
		uart_data[size + 1] ^= uart_data[i];

	set_bit(TTY_DO_WRITE_WAKEUP, &tty->flags);
	err = tty->ops->write(tty, uart_data, size + 2);
	if (err < 0)
		return err;

	return count;
}

static int ev3_uart_match_input_port(struct device *dev, const void *data)
{
	struct lego_port_device *pdev = to_lego_port_device(dev);
	const char *tty_name = data;

	if (!pdev->port_alias)
		return 0;

	return !strcmp(pdev->port_alias, tty_name);
}

static void ev3_uart_set_baud_rate(struct tty_struct *tty, speed_t speed)
{
	struct ktermios old_termios = tty->termios;

	tty_wait_until_sent(tty, 0);
	down_write(&tty->termios_rwsem);
	tty_encode_baud_rate(tty, speed, speed);
	if (tty->ops->set_termios)
		tty->ops->set_termios(tty, &old_termios);
	up_write(&tty->termios_rwsem);
}

static int ev3_uart_register_sensor(struct ev3_uart_port_data *port)
{
	int err;

	port->sensor.context = port->tty;
	err = register_lego_sensor(&port->sensor, port->tty->dev);
	if (err < 0) {
		port->sensor.context = NULL;
		dev_err(port->tty->dev,
			"Could not register UART sensor on tty %s (%d)\n",
			port->tty->name, err);
	}

	return err;
}

/*
 * The sensor has sent all information about itself. It waits for an ACK and then
 * starts sending data at the new baud rate.
 */
static void ev3_uart_connect_work(struct work_struct *work)
{
	struct ev3_uart_port_data *port = container_of(work,
				struct ev3_uart_port_data, connect_work);
	struct tty_struct *tty = port->tty;

	msleep(10);
	ev3_uart_write_byte(tty, EV3_UART_SYS_ACK);

	if (port->sensor.context)
		dev_err(tty->dev, "Reconnected due to: %s\n", port->last_err);
	else if (ev3_uart_register_sensor(port))
		return;

	usleep_range(4000, 5000);
	ev3_uart_set_baud_rate(tty, port->new_baud_rate);

	port->partial_msg_size = 0;
	set_bit(EV3_UART_PORT_DATA_REC, &port->flags);
	clear_bit(EV3_UART_PORT_SWITCHING, &port->flags);
	schedule_delayed_work(&port->keep_alive_work, 1);

	/* restore the previous user-selected mode */
	if (port->sensor.mode != port->requested_mode)
		ev3_uart_set_mode(tty, port->requested_mode);
}

static void ev3_uart_reset_work(struct work_struct *work)
{
	struct ev3_uart_port_data *port = container_of(work,
				struct ev3_uart_port_data, reset_work);

	cancel_delayed_work_sync(&port->keep_alive_work);
	ev3_uart_set_baud_rate(port->tty, EV3_UART_SPEED_MIN);
	port->partial_msg_size = 0;
	clear_bit(EV3_UART_PORT_INFO_DONE, &port->flags);
	clear_bit(EV3_UART_PORT_SYNCED, &port->flags);
	clear_bit(EV3_UART_PORT_SWITCHING, &port->flags);
}

/* Drop the connection and wait for the sensor to introduce itself again. */
static void ev3_uart_reset(struct ev3_uart_port_data *port, const char *reason)
{
	if (test_and_set_bit(EV3_UART_PORT_SWITCHING, &port->flags))
		return;

	dev_dbg(port->tty->dev, "reset: %s\n", reason);
	port->last_err = reason;
	schedule_work(&port->reset_work);
}

static void ev3_uart_keep_alive_work(struct work_struct *work)
{
	struct ev3_uart_port_data *port = container_of(to_delayed_work(work),
				struct ev3_uart_port_data, keep_alive_work);

	if (!ev3_uart_is_connected(port))
		return;

	if (!test_and_clear_bit(EV3_UART_PORT_DATA_REC, &port->flags)
	    && ++port->num_data_err > EV3_UART_MAX_DATA_ERR) {
		ev3_uart_reset(port, "No data since last keep-alive.");
		return;
	}

	/* NACK is sent as a keep-alive */
	ev3_uart_write_byte(port->tty, EV3_UART_SYS_NACK);

	schedule_delayed_work(&port->keep_alive_work,
			      msecs_to_jiffies(EV3_UART_DATA_KEEP_ALIVE_TIMEOUT));
}

static void ev3_uart_start_info(struct ev3_uart_port_data *port, u8 type)
{
	int i;

	port->sensor.num_modes = 1;
	port->sensor.num_view_modes = 1;

	for (i = 0; i <= EV3_UART_MODE_MAX; i++)
		port->mode_info[i] = ev3_uart_default_mode_info;

	port->type_id = type;

	/* use a generic name if there is no well-known name */
	snprintf(port->device_name, LEGO_SENSOR_NAME_SIZE,
		 EV3_UART_SENSOR_NAME("%u"), type);
	for (i = 0; i < NUM_LEGO_EV3_SENSOR_TYPES; i++) {
		if (type == ev3_uart_sensor_defs[i].type_id) {
			strscpy(port->device_name, ev3_uart_sensor_defs[i].name,
				LEGO_SENSOR_NAME_SIZE);
			break;
		}
	}

	port->partial_msg_size = 0;
	port->info_flags = EV3_UART_INFO_FLAG_CMD_TYPE;
	port->num_data_err = 0;
	set_bit(EV3_UART_PORT_SYNCED, &port->flags);
}

/*
 * To get in sync with the data stream from the sensor, we look for a valid TYPE
 * command. Returns the number of bytes used.
 */
static size_t ev3_uart_sync(struct ev3_uart_port_data *port, const u8 *cp,
			    size_t count)
{
	size_t pos = 0;

	while (pos < count) {
		port->msg[port->partial_msg_size++] = cp[pos++];
		if (port->partial_msg_size < 3)
			continue;

		if (port->msg[0] == (EV3_UART_MSG_TYPE_CMD | EV3_UART_CMD_TYPE)
		    && port->msg[1] && port->msg[1] <= EV3_UART_TYPE_MAX
		    && port->msg[2] == (0xFF ^ port->msg[0] ^ port->msg[1])) {
			ev3_uart_start_info(port, port->msg[1]);
			break;
		}

		port->msg[0] = port->msg[1];
		port->msg[1] = port->msg[2];
		port->partial_msg_size--;
	}

	return pos;
}

/*
 * The functions below handle one complete message with a valid checksum. They
 * return NULL or the reason why the connection has to be started again.
 */

static const char *ev3_uart_receive_sys(struct ev3_uart_port_data *port, u8 cmd)
{
	if (cmd != EV3_UART_SYS_ACK)
		return NULL;

	if (!port->sensor.num_modes)
		return "Received ACK before all mode INFO.";
	if ((port->info_flags & EV3_UART_INFO_FLAG_REQUIRED)
	    != EV3_UART_INFO_FLAG_REQUIRED)
		return "Did not receive all required INFO.";

	set_bit(EV3_UART_PORT_SWITCHING, &port->flags);
	set_bit(EV3_UART_PORT_INFO_DONE, &port->flags);
	schedule_work(&port->connect_work);

	return NULL;
}

static const char *ev3_uart_receive_cmd(struct ev3_uart_port_data *port,
					const u8 *message, int msg_size)
{
	u32 speed;

	switch (message[0] & EV3_UART_MSG_CMD_MASK) {
	case EV3_UART_CMD_MODES:
		if (test_and_set_bit(EV3_UART_INFO_BIT_CMD_MODES, &port->info_flags))
			return "Received duplicate modes INFO.";
		if (message[1] > EV3_UART_MODE_MAX)
			return "Number of modes is out of range.";
		port->sensor.num_modes = message[1] + 1;
		if (msg_size > 3)
			port->sensor.num_view_modes = message[2] + 1;
		else
			port->sensor.num_view_modes = port->sensor.num_modes;
		return NULL;
	case EV3_UART_CMD_SPEED:
		if (test_and_set_bit(EV3_UART_INFO_BIT_CMD_SPEED, &port->info_flags))
			return "Received duplicate speed INFO.";
		if (msg_size < 6)
			return "Speed message is too short.";
		speed = get_unaligned_le32(message + 1);
		if (speed < EV3_UART_SPEED_MIN || speed > EV3_UART_SPEED_MAX)
			return "Speed is out of range.";
		port->new_baud_rate = speed;
		return NULL;
	default:
		return "Unknown command.";
	}
}

static const char *ev3_uart_receive_format(struct ev3_uart_port_data *port,
					   struct lego_sensor_mode_info *info,
					   u8 mode, const u8 *message,
					   int msg_size)
{
	if (msg_size < 7)
		return "Invalid format message size.";

	/* LEGO EV3 Color sensor reports wrong value for RGB-RAW mode */
	if (port->type_id == EV3_UART_TYPE_ID_COLOR && mode == 4)
		info->data_sets = 4;
	else
		info->data_sets = message[2];
	if (!info->data_sets)
		return "Invalid number of data sets.";
	if ((port->info_flags & EV3_UART_INFO_FLAG_REQUIRED)
	    != EV3_UART_INFO_FLAG_REQUIRED)
		return "Did not receive all required INFO.";

	switch (message[3]) {
	case EV3_UART_DATA_8:
		info->data_type = LEGO_SENSOR_DATA_S8;
		break;
	case EV3_UART_DATA_16:
		info->data_type = LEGO_SENSOR_DATA_S16;
		break;
	case EV3_UART_DATA_32:
		info->data_type = LEGO_SENSOR_DATA_S32;
		break;
	case EV3_UART_DATA_FLOAT:
		info->data_type = LEGO_SENSOR_DATA_FLOAT;
		break;
	default:
		return "Invalid data type.";
	}
	if (lego_sensor_get_raw_data_size(info) > LEGO_SENSOR_RAW_DATA_SIZE)
		return "Too many data sets.";

	info->figures = message[4];
	info->decimals = message[5];
	if (port->info_flags & EV3_UART_INFO_FLAG_INFO_RAW) {
		info->raw_min = lego_sensor_ftoi(port->raw_min, 0);
		info->raw_max = lego_sensor_ftoi(port->raw_max, 0);
	}
	if (port->info_flags & EV3_UART_INFO_FLAG_INFO_PCT) {
		info->pct_min = lego_sensor_ftoi(port->pct_min, 0);
		info->pct_max = lego_sensor_ftoi(port->pct_max, 0);
	}
	if (port->info_flags & EV3_UART_INFO_FLAG_INFO_SI) {
		info->si_min = lego_sensor_ftoi(port->si_min, info->decimals);
		info->si_max = lego_sensor_ftoi(port->si_max, info->decimals);
	}

	/* modes are sent from the last one to the first one */
	if (port->sensor.mode)
		port->sensor.mode--;

	return NULL;
}

static const char *ev3_uart_receive_range(struct ev3_uart_port_data *port,
					  int info_bit, const u8 *message,
					  int msg_size, u32 *min, u32 *max)
{
	if (test_and_set_bit(info_bit, &port->info_flags))
		return "Received duplicate scaling INFO.";
	if (msg_size < 11)
		return "Scaling INFO is too short.";
	*min = get_unaligned_le32(message + 2);
	*max = get_unaligned_le32(message + 6);

	return NULL;
}

static const char *ev3_uart_receive_info(struct ev3_uart_port_data *port,
					 u8 *message, int msg_size)
{
	u8 mode = message[0] & EV3_UART_MSG_CMD_MASK;
	struct lego_sensor_mode_info *info = &port->mode_info[mode];
	u8 type = message[1];

	/*
	 * Strings may not have a null terminator. We are done with the checksum
	 * at this point, so there is room for one.
	 */
	message[msg_size - 1] = 0;

	if (type == EV3_UART_INFO_NAME) {
		port->info_flags &= ~EV3_UART_INFO_FLAG_ALL_INFO;
		if (message[2] < 'A' || message[2] > 'z')
			return "Invalid name INFO.";
		if (strlen(message + 2) > EV3_UART_MODE_NAME_SIZE)
			return "Name is too long.";
		strscpy(info->name, message + 2);
		port->sensor.mode = mode;
		port->info_flags |= EV3_UART_INFO_FLAG_INFO_NAME;
		return NULL;
	}

	if (type != EV3_UART_INFO_RAW && type != EV3_UART_INFO_PCT
	    && type != EV3_UART_INFO_SI && type != EV3_UART_INFO_UNITS
	    && type != EV3_UART_INFO_FORMAT)
		return NULL;
	if (port->sensor.mode != mode)
		return "Received INFO for incorrect mode.";

	switch (type) {
	case EV3_UART_INFO_RAW:
		return ev3_uart_receive_range(port, EV3_UART_INFO_BIT_INFO_RAW,
					      message, msg_size,
					      &port->raw_min, &port->raw_max);
	case EV3_UART_INFO_PCT:
		return ev3_uart_receive_range(port, EV3_UART_INFO_BIT_INFO_PCT,
					      message, msg_size,
					      &port->pct_min, &port->pct_max);
	case EV3_UART_INFO_SI:
		return ev3_uart_receive_range(port, EV3_UART_INFO_BIT_INFO_SI,
					      message, msg_size,
					      &port->si_min, &port->si_max);
	case EV3_UART_INFO_UNITS:
		if (test_and_set_bit(EV3_UART_INFO_BIT_INFO_UNITS, &port->info_flags))
			return "Received duplicate SI units INFO.";
		strscpy(info->units, message + 2);
		return NULL;
	default:
		if (test_and_set_bit(EV3_UART_INFO_BIT_INFO_FORMAT, &port->info_flags))
			return "Received duplicate format INFO.";
		return ev3_uart_receive_format(port, info, mode, message, msg_size);
	}
}

static const char *ev3_uart_receive_data(struct ev3_uart_port_data *port,
					 const u8 *message, int msg_size)
{
	u8 mode = message[0] & EV3_UART_MSG_CMD_MASK;

	if (!test_bit(EV3_UART_PORT_INFO_DONE, &port->flags))
		return "Received DATA before INFO was complete.";

	memcpy(port->mode_info[mode].raw_data, message + 1, msg_size - 2);

	if (mode != port->sensor.mode) {
		if (mode != port->new_mode)
			return "Unexpected mode.";
		port->sensor.mode = mode;
		kobject_uevent(&port->sensor.dev.kobj, KOBJ_CHANGE);
	}
	if (mode == port->new_mode
	    && test_and_clear_bit(EV3_UART_PORT_MODE_PENDING, &port->flags))
		complete(&port->mode_completion);

	set_bit(EV3_UART_PORT_DATA_REC, &port->flags);
	if (port->num_data_err)
		port->num_data_err--;

	return NULL;
}

static bool ev3_uart_checksum_ok(struct ev3_uart_port_data *port,
				 const u8 *message, int msg_size)
{
	u8 chksum = 0xFF;
	int i;

	if (msg_size == 1)
		return true;

	for (i = 0; i < msg_size - 1; i++)
		chksum ^= message[i];

	/*
	 * The LEGO EV3 color sensor sends bad checksums for RGB-RAW data
	 * (mode 4). The check here could be improved if someone can find a
	 * pattern.
	 */
	return chksum == message[msg_size - 1]
	       || (port->type_id == EV3_UART_TYPE_ID_COLOR && message[0] == 0xDC);
}

static const char *ev3_uart_receive_message(struct ev3_uart_port_data *port,
					    u8 *message, int msg_size)
{
	if (!ev3_uart_checksum_ok(port, message, msg_size)) {
		if (!test_bit(EV3_UART_PORT_INFO_DONE, &port->flags))
			return "Bad checksum.";
		port->num_data_err++;
		return NULL;
	}

	switch (message[0] & EV3_UART_MSG_TYPE_MASK) {
	case EV3_UART_MSG_TYPE_SYS:
		return ev3_uart_receive_sys(port, message[0] & EV3_UART_MSG_CMD_MASK);
	case EV3_UART_MSG_TYPE_CMD:
		return ev3_uart_receive_cmd(port, message, msg_size);
	case EV3_UART_MSG_TYPE_INFO:
		return ev3_uart_receive_info(port, message, msg_size);
	default:
		return ev3_uart_receive_data(port, message, msg_size);
	}
}

/*
 * Transmission errors matter only while the sensor introduces itself. After that
 * bad messages are caught by the checksum, and the keep-alive notices when the
 * sensor is gone.
 */
static const char *ev3_uart_check_flags(struct ev3_uart_port_data *port,
					const u8 *fp, size_t count)
{
	size_t i;

	if (!fp || !test_bit(EV3_UART_PORT_SYNCED, &port->flags))
		return NULL;

	for (i = 0; i < count; i++) {
		if (fp[i] == TTY_NORMAL)
			continue;
		if (fp[i] == TTY_BREAK)
			return "received break";
		if (!test_bit(EV3_UART_PORT_INFO_DONE, &port->flags))
			return "transmission error";
	}

	return NULL;
}

static size_t ev3_uart_receive_buf2(struct tty_struct *tty,
				    const u8 *cp, const u8 *fp, size_t count)
{
	struct ev3_uart_port_data *port = tty->disc_data;
	u8 message[EV3_UART_MAX_MESSAGE_SIZE];
	const char *err;
	size_t pos = 0;

	err = ev3_uart_check_flags(port, fp, count);
	if (err) {
		ev3_uart_reset(port, err);
		return count;
	}

	while (pos < count) {
		bool info_done;
		int missing, msg_size;
		u8 header;

		if (test_bit(EV3_UART_PORT_SWITCHING, &port->flags)
		    || test_bit(EV3_UART_PORT_CLOSING, &port->flags))
			return count;

		if (!test_bit(EV3_UART_PORT_SYNCED, &port->flags)) {
			pos += ev3_uart_sync(port, cp + pos, count - pos);
			continue;
		}

		header = port->partial_msg_size ? port->msg[0] : cp[pos];
		if (header == 0xFF && !port->partial_msg_size) {
			/*
			 * Sometimes we get 0xFF after switching baud rates, so
			 * just ignore it.
			 */
			pos++;
			continue;
		}
		msg_size = ev3_uart_msg_size(header);
		info_done = test_bit(EV3_UART_PORT_INFO_DONE, &port->flags);

		if (info_done
		    && ((header & EV3_UART_MSG_TYPE_MASK) != EV3_UART_MSG_TYPE_DATA
			|| msg_size > EV3_UART_MAX_MESSAGE_SIZE - 1)) {
			/*
			 * If we are receiving data, sometimes there can be a
			 * hardware buffer overflow and we get out of sync. So
			 * keep trying to get back in sync.
			 */
			if (port->partial_msg_size)
				memmove(port->msg, port->msg + 1,
					--port->partial_msg_size);
			else
				pos++;
			continue;
		}

		if (msg_size > EV3_UART_MAX_MESSAGE_SIZE) {
			ev3_uart_reset(port, "Bad message size");
			return count;
		}

		missing = msg_size - port->partial_msg_size;
		if (missing > 0 && missing > count - pos) {
			memcpy(port->msg + port->partial_msg_size, cp + pos,
			       count - pos);
			port->partial_msg_size += count - pos;
			return count;
		}

		if (missing < 0) {
			/*
			 * After skipping a bad header the buffer can hold more
			 * than this message.
			 */
			memcpy(message, port->msg, msg_size);
			port->partial_msg_size -= msg_size;
			memmove(port->msg, port->msg + msg_size,
				port->partial_msg_size);
		} else {
			memcpy(message, port->msg, port->partial_msg_size);
			memcpy(message + port->partial_msg_size, cp + pos, missing);
			pos += missing;
			port->partial_msg_size = 0;
		}

		err = ev3_uart_receive_message(port, message, msg_size);
		if (err) {
			ev3_uart_reset(port, err);
			return count;
		}
	}

	return count;
}

static int ev3_uart_open(struct tty_struct *tty)
{
	struct ktermios old_termios = tty->termios;
	struct ev3_uart_port_data *port;
	struct device *in_port_dev;

	port = kzalloc(sizeof(struct ev3_uart_port_data), GFP_KERNEL);
	if (!port)
		return -ENOMEM;

	port->tty = tty;
	port->new_baud_rate = EV3_UART_SPEED_MIN;
	port->type_id = EV3_UART_TYPE_UNKNOWN;
	port->sensor.name = port->device_name;
	port->last_err = "";
	/*
	 * This is a special case for the input ports on the EV3 brick.
	 * We use the name of the input port instead of the tty to make
	 * it easier to know which sensor is which.
	 */
	in_port_dev = class_find_device(&lego_port_class, NULL,
					port->tty->name,
					ev3_uart_match_input_port);
	if (in_port_dev) {
		port->in_port = to_lego_port_device(in_port_dev);
		port->sensor.address = port->in_port->address;
	} else {
		port->sensor.address = port->tty->name;
	}
	port->sensor.mode_info = port->mode_info;
	port->sensor.set_mode = ev3_uart_set_mode;
	port->sensor.direct_write = ev3_uart_direct_write;
	INIT_WORK(&port->connect_work, ev3_uart_connect_work);
	INIT_WORK(&port->reset_work, ev3_uart_reset_work);
	INIT_DELAYED_WORK(&port->keep_alive_work, ev3_uart_keep_alive_work);
	mutex_init(&port->mode_lock);
	init_completion(&port->mode_completion);
	tty->disc_data = port;

	/* set baud rate and other port settings */
	down_write(&tty->termios_rwsem);
	tty->termios.c_iflag &=
		~(IGNBRK	/* disable ignore break */
		| BRKINT	/* disable break causes interrupt */
		| PARMRK	/* disable mark parity errors */
		| ISTRIP	/* disable clear high bit of input characters */
		| INLCR		/* disable translate NL to CR */
		| IGNCR		/* disable ignore CR */
		| ICRNL		/* disable translate CR to NL */
		| IXON);	/* disable enable XON/XOFF flow control */

	/* disable postprocess output characters */
	tty->termios.c_oflag &= ~OPOST;

	tty->termios.c_lflag &=
		~(ECHO		/* disable echo input characters */
		| ECHONL	/* disable echo new line */
		| ICANON	/* disable erase, kill, werase, and rprnt
				   special characters */
		| ISIG		/* disable interrupt, quit, and suspend special
				   characters */
		| IEXTEN);	/* disable non-POSIX special characters */

	/* 2400 baud, 8bits, no parity, 1 stop */
	tty->termios.c_cflag = B2400 | CS8 | CREAD | HUPCL | CLOCAL;
	tty->ops->set_termios(tty, &old_termios);
	up_write(&tty->termios_rwsem);
	tty->ops->tiocmset(tty, 0, ~0); /* clear all */

	tty->receive_room = 65536;

	/* flush any existing data in the buffer */
	if (tty->ldisc->ops->flush_buffer)
		tty->ldisc->ops->flush_buffer(tty);
	tty_driver_flush_buffer(tty);

	return 0;
}

static void ev3_uart_close(struct tty_struct *tty)
{
	struct ev3_uart_port_data *port = tty->disc_data;

	set_bit(EV3_UART_PORT_CLOSING, &port->flags);
	complete(&port->mode_completion);

	cancel_work_sync(&port->connect_work);
	cancel_work_sync(&port->reset_work);
	cancel_delayed_work_sync(&port->keep_alive_work);
	if (port->sensor.context)
		unregister_lego_sensor(&port->sensor);
	if (port->in_port)
		put_device(&port->in_port->dev);
	tty->disc_data = NULL;
	kfree(port);
}

static struct tty_ldisc_ops ev3_uart_ldisc = {
	.name			= "n_legoev3",
	.num			= N_LEGOEV3,
	.open			= ev3_uart_open,
	.close			= ev3_uart_close,
	.ioctl			= tty_mode_ioctl,
	.receive_buf2		= ev3_uart_receive_buf2,
	.owner			= THIS_MODULE,
};

static int __init ev3_uart_init(void)
{
	int err;

	err = tty_register_ldisc(&ev3_uart_ldisc);
	if (err) {
		pr_err("Could not register EV3 UART sensor line discipline. (%d)\n",
			err);
		return err;
	}

	pr_info("Registered EV3 UART sensor line discipline. (%d)\n", N_LEGOEV3);

	return 0;
}
module_init(ev3_uart_init);

static void __exit ev3_uart_exit(void)
{
	tty_unregister_ldisc(&ev3_uart_ldisc);
}
module_exit(ev3_uart_exit);

MODULE_DESCRIPTION("LEGO MINDSTORMS EV3 sensor tty line discipline");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS_LDISC(N_LEGOEV3);
