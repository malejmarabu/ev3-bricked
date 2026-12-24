// SPDX-License-Identifier: GPL-2.0-only
/*
 * RCX/Power Functions Motor device driver
 *
 * Copyright (C) 2014 David Lechner <david@lechnology.com>
 */

/**
 * DOC: userspace
 *
 * The ``rcx-motor`` module provides a :ref:`dc-motor-class` interface for RCX
 * motors, Power Functions motors or any other 9V rated DC motor connected to an
 * output port. You can find the devices bound to this driver in the directory
 * ``/sys/bus/lego/drivers/rcx-motor``.
 */

#include <linux/device.h>
#include <linux/module.h>
#include <linux/slab.h>

#include <lego.h>
#include <dc_motor_class.h>
#include <lego_port_class.h>

struct rcx_motor_data {
	struct dc_motor_device motor;
};

static int rcx_motor_probe(struct lego_device *motor)
{
	struct rcx_motor_data *data;
	int err;

	if (WARN_ON(!motor->port->dc_motor_ops))
		return -EINVAL;

	data = kzalloc(sizeof(struct rcx_motor_data), GFP_KERNEL);
	if (IS_ERR(data))
		return -ENOMEM;

	data->motor.name = motor->name;
	data->motor.address = motor->port->address;
	data->motor.ops = motor->port->dc_motor_ops;
	data->motor.context = motor->port->context;

	err = register_dc_motor(&data->motor, &motor->dev);
	if (err)
		goto err_register_dc_motor;

	dev_set_drvdata(&motor->dev, data);

	return 0;

err_register_dc_motor:
	kfree(data);

	return err;
}

static void rcx_motor_remove(struct lego_device *motor)
{
	struct rcx_motor_data *data = dev_get_drvdata(&motor->dev);

	unregister_dc_motor(&data->motor);
	dev_set_drvdata(&motor->dev, NULL);
	kfree(data);
}

struct lego_device_driver rcx_motor_driver = {
	.probe	= rcx_motor_probe,
	.remove	= rcx_motor_remove,
	.driver = {
		.name	= "rcx-motor",
		.owner	= THIS_MODULE,
	},
};
lego_device_driver(rcx_motor_driver);

MODULE_DESCRIPTION("RCX/Power Functions motor driver");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS("lego:rcx-motor");

