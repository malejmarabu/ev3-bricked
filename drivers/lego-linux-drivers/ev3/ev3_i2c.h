/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __EV3_I2C_H
#define __EV3_I2C_H

#include <linux/types.h>

struct device;
struct gpio_desc;
struct i2c_adapter;

struct i2c_adapter *ev3_i2c_add(struct device *dev, int nr,
				struct gpio_desc *scl, struct gpio_desc *sda);
void ev3_i2c_enable(struct i2c_adapter *adap, bool enable);
bool ev3_i2c_line_high(struct i2c_adapter *adap);

#endif /* __EV3_I2C_H */
