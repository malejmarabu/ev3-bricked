// SPDX-License-Identifier: GPL-2.0-only
/*
 * LEGO device bus driver
 *
 * Copyright (C) 2014 David Lechner <david@lechnology.com>
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/gpio.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/string.h>

#include <lego.h>
#include <lego_port_class.h>

static void lego_device_release(struct device *dev)
{
	struct lego_device *ldev = to_lego_device(dev);

	of_node_put(dev->of_node);
	kfree(ldev->dev.platform_data);
	kfree(ldev);
}

/**
 * lego_device_register - Register a new device on the lego bus.
 * @name: The name of the device.
 * @type: The type of device.
 * @port: The port the device is attached to.
 * @platform_data: Device specific data that depends on the device type (optional).
 * @platform_data_size: Size of platform data.
 */
struct lego_device *lego_device_register(const char *name,
					 const struct device_type *type,
					 struct lego_port_device *port,
					 void *platform_data,
					 size_t platform_data_size)
{
	struct lego_device *ldev;
	int err;

	if (!name || !type || !port)
		return ERR_PTR(-EINVAL);

	ldev = kzalloc(sizeof(*ldev), GFP_KERNEL);
	if (!ldev)
		return ERR_PTR(-ENOMEM);

	device_initialize(&ldev->dev);
	/*
	 * HACK: iio callback buffers are limited to one iio device. We have
	 * two (ADC and tacho), so we have an extra device tree node for motors
	 * on EV3 to have something to use to look up the tacho iio channel
	 */
	ldev->dev.of_node = of_get_child_by_name(port->dev.parent->of_node, "motor");
	ldev->dev.parent = &port->dev;
	ldev->dev.type = type;
	ldev->dev.bus = &lego_bus_type;
	ldev->dev.release = lego_device_release;
	ldev->port = port;
	strscpy(ldev->name, name);

	err = dev_set_name(&ldev->dev, "%s:%s", port->address, ldev->name);
	if (err)
		goto err_put_device;

	if (platform_data) {
		ldev->dev.platform_data = kmemdup(platform_data,
						  platform_data_size, GFP_KERNEL);
		if (!ldev->dev.platform_data) {
			err = -ENOMEM;
			goto err_put_device;
		}
	}

	err = device_add(&ldev->dev);
	if (err) {
		dev_err(&port->dev, "Failed to add device '%s' (%d)\n", name, err);
		goto err_put_device;
	}

	dev_info(ldev->dev.parent, "Added new device '%s'\n", dev_name(&ldev->dev));

	return ldev;

err_put_device:
	put_device(&ldev->dev);

	return ERR_PTR(err);
}
EXPORT_SYMBOL_GPL(lego_device_register);

void lego_device_unregister(struct lego_device *ldev)
{
	if (!ldev)
		return;

	dev_info(ldev->dev.parent, "Removed device '%s'\n", dev_name(&ldev->dev));

	device_unregister(&ldev->dev);
}
EXPORT_SYMBOL_GPL(lego_device_unregister);

int lego_device_driver_register(struct lego_device_driver *drv)
{
	drv->driver.bus = &lego_bus_type;

	return driver_register(&drv->driver);
}
EXPORT_SYMBOL_GPL(lego_device_driver_register);

void lego_device_driver_unregister(struct lego_device_driver *drv)
{
	driver_unregister(&drv->driver);
}
EXPORT_SYMBOL_GPL(lego_device_driver_unregister);

static ssize_t modalias_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	return sysfs_emit(buf, "lego:%s\n", dev->type->name);
}

static DEVICE_ATTR_RO(modalias);

static struct attribute *lego_bus_dev_attrs[] = {
	&dev_attr_modalias.attr,
	NULL
};
ATTRIBUTE_GROUPS(lego_bus_dev);

static int lego_bus_match(struct device *dev, const struct device_driver *drv)
{
	struct lego_device *ldev = to_lego_device(dev);
	struct lego_device_driver *ldrv = to_lego_device_driver(drv);
	const struct lego_device_id *id = ldrv->id_table;

	/* device type name must match driver name */
	if (strcmp(ldev->dev.type->name, drv->name))
		return 0;

	/* match entry from id table if there is one */
	if (id) {
		while (id->name[0]) {
			if (!strcmp(ldev->name, id->name)) {
				ldev->entry_id = id;
				return 1;
			}
			id++;
		}
		return 0;
	}

	return !strcmp(ldev->name, drv->name);
}

static int lego_bus_uevent(const struct device *dev, struct kobj_uevent_env *env)
{
	struct lego_device *ldev = to_lego_device(dev);
	int err;

	err = add_uevent_var(env, "LEGO_DRIVER_NAME=%s", ldev->name);
	if (err)
		return err;
	err = add_uevent_var(env, "LEGO_ADDRESS=%s", ldev->port->address);
	if (err)
		return err;
	err = add_uevent_var(env, "MODALIAS=lego:%s", dev->type->name);
	if (err)
		return err;

	return 0;
}

static int lego_bus_probe(struct device *dev)
{
	struct lego_device_driver *ldrv = to_lego_device_driver(dev->driver);

	return ldrv->probe ? ldrv->probe(to_lego_device(dev)) : 0;
}

static void lego_bus_remove(struct device *dev)
{
	struct lego_device_driver *ldrv = to_lego_device_driver(dev->driver);

	if (ldrv->remove)
		ldrv->remove(to_lego_device(dev));
}

static void lego_bus_shutdown(struct device *dev)
{
	struct lego_device_driver *ldrv;

	if (!dev->driver)
		return;
	ldrv = to_lego_device_driver(dev->driver);
	if (ldrv->shutdown)
		ldrv->shutdown(to_lego_device(dev));
}

struct bus_type lego_bus_type = {
	.name		= "lego",
	.dev_groups	= lego_bus_dev_groups,
	.match		= lego_bus_match,
	.uevent		= lego_bus_uevent,
	.probe		= lego_bus_probe,
	.remove		= lego_bus_remove,
	.shutdown	= lego_bus_shutdown,
};
EXPORT_SYMBOL_GPL(lego_bus_type);

static int __init lego_bus_init(void)
{
	return bus_register(&lego_bus_type);
}
module_init(lego_bus_init);

static void __exit lego_bus_exit(void)
{
	bus_unregister(&lego_bus_type);
}
module_exit(lego_bus_exit);

MODULE_DESCRIPTION("LEGO device bus");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL");
