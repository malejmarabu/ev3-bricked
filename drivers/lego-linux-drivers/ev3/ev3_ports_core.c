// SPDX-License-Identifier: GPL-2.0-only
/*
 * Support for the input and output ports on LEGO MINDSTORMS EV3
 *
 * Copyright (C) 2013-2014,2016 David Lechner <david@lechnology.com>
 */

/**
 * DOC: userspace
 *
 * By default, a sysfs device is created for each input and output port on the
 * EV3. See the `input ports`_ and `output ports`_ driver descriptions for more
 * information on how these work. There is a single module for input and output
 * ports named ``ev3_ports``.
 */

#include <linux/console.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>

#include <lego_port_class.h>

static void ev3_ports_disable_node(struct device_node *np)
{
	struct property *newprop;

	newprop = kzalloc(sizeof(*newprop), GFP_KERNEL);
	if (!newprop)
		return;

	newprop->name = kstrdup("status", GFP_KERNEL);
	newprop->value = kstrdup("disabled", GFP_KERNEL);
	newprop->length = sizeof("disabled");
	if (!newprop->name || !newprop->value || of_add_property(np, newprop)) {
		kfree(newprop->name);
		kfree(newprop->value);
		kfree(newprop);
	}
	of_node_set_flag(np, OF_POPULATED);
}

static int ev3_ports_probe(struct platform_device *pdev)
{
	struct device_node *child;
	struct console *con;
	const char *tty_name;
	char con_name[20];
	int err;

	for_each_available_child_of_node(pdev->dev.of_node, child) {
		/* ev3dev,tty-name property is optional */
		err = of_property_read_string(child, "ev3dev,tty-name",
					      &tty_name);
		if (err)
			continue;

		/*
		 * if the child node has a tty associated with it and the tty
		 * is being used as a console, then disable that node so we
		 * don't interfere with the console
		 */
		console_list_lock();
		for_each_console(con) {
			snprintf(con_name, 20, "%s%d", con->name, con->index);
			if (strcmp(tty_name, con_name) == 0) {
				dev_info(&pdev->dev,
					"Skipping %s due to UART in use\n",
					 of_node_full_name(child));
				ev3_ports_disable_node(child);
			}
		}
		console_list_unlock();
	}

	err = of_platform_populate(pdev->dev.of_node, NULL, NULL, &pdev->dev);
	if (err < 0)
		return dev_err_probe(&pdev->dev, err, "Error populating children\n");

	return 0;
}

static void ev3_ports_remove(struct platform_device *pdev)
{
	of_platform_depopulate(&pdev->dev);
}

static const struct of_device_id ev3_ports_dt_ids[] = {
	{ .compatible = "ev3dev,ev3-ports", },
	{ }
};
MODULE_DEVICE_TABLE(of, ev3_ports_dt_ids);

static struct platform_driver ev3_ports_driver = {
	.driver	= {
		.name	= "ev3-ports",
		.of_match_table = ev3_ports_dt_ids,
	},
	.probe	= ev3_ports_probe,
	.remove	= ev3_ports_remove,
};

module_platform_driver(ev3_ports_driver);

MODULE_DESCRIPTION("Support for LEGO MINDSTORMS EV3 input and output ports.");
MODULE_AUTHOR("David Lechner <david@lechnology.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:ev3-ports");
