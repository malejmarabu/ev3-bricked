// SPDX-License-Identifier: GPL-2.0-only
/*
 * Motors that are regulated by the PRU
 *
 * Copyright (C) 2026 the BRICKED developers
 *
 * The output ports send commands for the PRU with this. The PRU confirms every one.
 * When it does not, or when its firmware is older than the kernel, Linux drives the
 * motors alone as before.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/spinlock.h>

#include "ev3_pru_motors.h"

/* the PRU confirms a command in less than 0.1 ms */
#define ACK_US		1000
/* so many commands in a row without an answer mean that it does not work */
#define MAX_MISSED	3

static bool enabled = true;
module_param(enabled, bool, 0644);
MODULE_PARM_DESC(enabled, "Regulate motors in the PRU, otherwise in Linux (default: Y)");

static struct ev3_pru_motors __iomem *pru_motors;
static unsigned int missed[EV3_PRU_MOTOR_NUM];
static bool broken;
static DEFINE_SPINLOCK(pru_lock);

static void ev3_pru_motors_remove(void *motors)
{
	guard(spinlock_irqsave)(&pru_lock);
	pru_motors = NULL;
}

/**
 * devm_ev3_pru_motors_add - the firmware that can regulate motors runs
 * @dev: device of the PRU
 * @motors: memory that is shared with it
 */
int devm_ev3_pru_motors_add(struct device *dev, struct ev3_pru_motors __iomem *motors)
{
	u32 magic = readl(&motors->magic);

	if (magic != EV3_PRU_MOTOR_MAGIC)
		return -ENODEV;

	scoped_guard(spinlock_irqsave, &pru_lock) {
		if (pru_motors)
			return -EBUSY;
		memset(missed, 0, sizeof(missed));
		broken = false;
		pru_motors = motors;
	}

	return devm_add_action_or_reset(dev, ev3_pru_motors_remove, motors);
}
EXPORT_SYMBOL_GPL(devm_ev3_pru_motors_add);

/* Can the PRU regulate motors now? */
bool ev3_pru_motors_ready(void)
{
	if (!READ_ONCE(enabled)) {
		WRITE_ONCE(broken, false);	/* the user can try it again */
		return false;
	}
	return READ_ONCE(pru_motors) && !READ_ONCE(broken);
}

/* Everything is written in this order, the PRU can look at any moment. */
static u32 ev3_pru_motor_write(struct ev3_pru_motor_cmd __iomem *to,
			       const struct ev3_pru_motor_cmd *cmd)
{
	u32 seq = readl(&to->seq) & ~1;

	writel(seq + 1, &to->seq);
	writel(cmd->ref, &to->ref);
	writel(cmd->step, &to->step);
	writel(cmd->base, &to->base);
	writew(cmd->kp, &to->kp);
	writew(cmd->kd, &to->kd);
	writew(cmd->max_error, &to->max_error);
	writew(cmd->direction, &to->direction);
	writel(seq + 2, &to->seq);

	return seq + 2;
}

/**
 * ev3_pru_motor_send - send a new command
 * @index: number of the motor
 * @cmd: the command, @seq does not matter
 *
 * Return: 0, or a negative error when the PRU cannot be used
 */
int ev3_pru_motor_send(unsigned int index, struct ev3_pru_motor_cmd *cmd)
{
	bool answered;

	if (!ev3_pru_motors_ready() || index >= EV3_PRU_MOTOR_NUM)
		return -ENODEV;

	guard(spinlock_irqsave)(&pru_lock);
	if (!pru_motors)
		return -ENODEV;

	/* the last command is some milliseconds old */
	answered = readl(&pru_motors->state[index].ack) == readl(&pru_motors->cmd[index].seq);
	missed[index] = answered ? 0 : missed[index] + 1;
	if (missed[index] >= MAX_MISSED) {
		missed[index] = 0;
		WRITE_ONCE(broken, true);
		pr_err("ev3-pru-motors: the PRU does not answer, Linux drives the motors\n");
		return -EIO;
	}
	ev3_pru_motor_write(&pru_motors->cmd[index], cmd);

	return 0;
}
EXPORT_SYMBOL_GPL(ev3_pru_motor_send);

/**
 * ev3_pru_motor_release - the PRU shall leave a motor alone
 * @index: number of the motor
 *
 * The output has no power then and belongs to Linux again. May sleep.
 */
int ev3_pru_motor_release(unsigned int index)
{
	const struct ev3_pru_motor_cmd nothing = {};
	unsigned long flags;
	u32 seq, ack;
	int us;

	if (index >= EV3_PRU_MOTOR_NUM)
		return -EINVAL;

	spin_lock_irqsave(&pru_lock, flags);
	if (!pru_motors) {
		spin_unlock_irqrestore(&pru_lock, flags);
		return -ENODEV;
	}
	seq = ev3_pru_motor_write(&pru_motors->cmd[index], &nothing);
	spin_unlock_irqrestore(&pru_lock, flags);

	for (us = 0; us < ACK_US; us += 20) {
		usleep_range(20, 50);
		scoped_guard(spinlock_irqsave, &pru_lock)
			ack = pru_motors ? readl(&pru_motors->state[index].ack) : seq;
		if (ack == seq)
			return 0;
	}

	return -ETIMEDOUT;
}
EXPORT_SYMBOL_GPL(ev3_pru_motor_release);

/* Power that the motor has now, EV3_PRU_MOTOR_FULL is 100 %. */
int ev3_pru_motor_power(unsigned int index)
{
	guard(spinlock_irqsave)(&pru_lock);

	return pru_motors && index < EV3_PRU_MOTOR_NUM ?
	       (s32)readl(&pru_motors->state[index].power) : 0;
}
EXPORT_SYMBOL_GPL(ev3_pru_motor_power);

MODULE_DESCRIPTION("Motors of LEGO MINDSTORMS EV3 regulated by the PRU");
MODULE_LICENSE("GPL");
