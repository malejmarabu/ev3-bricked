/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Motors that are regulated by the PRU
 *
 * Copyright (C) 2026 the BRICKED developers
 */

#ifndef __EV3_PRU_MOTORS_H
#define __EV3_PRU_MOTORS_H

#include <linux/err.h>
#include <linux/kconfig.h>
#include <linux/types.h>

#include <ev3_pru_motor.h>

struct device;

#if IS_ENABLED(CONFIG_LEGOEV3_PORTS)
int devm_ev3_pru_motors_add(struct device *dev, struct ev3_pru_motors __iomem *motors);
bool ev3_pru_motors_ready(void);
int ev3_pru_motor_send(unsigned int index, struct ev3_pru_motor_cmd *cmd);
int ev3_pru_motor_release(unsigned int index);
int ev3_pru_motor_power(unsigned int index);
#else
static inline int devm_ev3_pru_motors_add(struct device *dev,
					  struct ev3_pru_motors __iomem *motors)
{
	return -ENODEV;
}
#endif

#endif /* __EV3_PRU_MOTORS_H */
