// SPDX-License-Identifier: GPL-2.0-only
/*
 * Motor driver for LEGO MINDSTORMS EV3
 *
 * Copyright (C) 2013-2014,2016 Ralph Hempel <rhempel@hempeldesigngroup.com>
 * Copyright (C) 2015-2016,2018 David Lechner <david@lechnology.com>
 */

/**
 * DOC: userspace
 *
 * The ``legoev3-motor`` module is used on devices like the EV3 where motors
 * are connected directly to the CPU rather than an external controller.
 */

#include <linux/cleanup.h>
#include <linux/device.h>
#include <linux/iio/consumer.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>

#include <lego.h>
#include <lego_sysfs.h>
#include <lego_port_class.h>
#include <dc_motor_class.h>
#include <tacho_motor_class.h>
#include <tacho_motor_helper.h>
#include <tacho_motor_regulator.h>

#include "legoev3_motor.h"
#include "../motors/ev3_motor.h"

/* a regulated motor needs a moment to overcome friction */
#define STALLED_MS		100
#define STALLED_REGULATED_MS	200
/* ... and only a motor that tries hard can be stalled, in % */
#define STALLED_DUTY		50

/* a movement ends this close to the target, in 1/1000 count */
#define ARRIVED			1000
/* ... or this close, when friction does not let it any nearer in time */
#define ARRIVED_LATE		3000
#define LATE_MS			300
/* slow enough to stop without a jerk, in 1/1000 count per second */
#define STOPPED_SPEED		(60 * 1000)

enum legoev3_motor_state {
	STATE_RUNNING,
	STATE_STOPPED,
	NUM_STATES,
};

struct legoev3_motor_data {
	struct tacho_motor_device tm;
	struct mutex lock;
	struct lego_device *ldev;
	struct iio_cb_buffer *cb_buffers;

	struct tm_regulator reg;
	ktime_t updated;	/* last step of the regulation */
	ktime_t planned;	/* since when the plan is at its end */
	int duty_rest;		/* part of the power smaller than 1 % */
	int ramp_down_ms;	/* 0 = not set by the user */

	ktime_t moved;		/* last change of the position */
	bool stalled;

	int position;		/* counts */
	int position_offset;
	s64 fine_position;	/* 1/1000 count, without the offset */
	s32 fine_speed;
	int duty_cycle;
	enum legoev3_motor_state state;
	enum tm_stop_action stop_action;	/* after a movement */
	bool stopping;
	bool regulated;		/* the port regulates the motor */
};

/*
 * Sets the power in 1/100 %. When the port has hardware that regulates the motor
 * faster, @r is for it, NULL means a constant power.
 *
 * note: must be called with ev3_tm->lock held
 */
static void set_power(struct legoev3_motor_data *ev3_tm,
		      const struct tm_regulator *r, int power)
{
	const struct dc_motor_ops *motor_ops = ev3_tm->ldev->port->dc_motor_ops;
	void *context = ev3_tm->ldev->port->context;
	int err, duty_cycle;

	power = clamp(power, -DC_MOTOR_MAX_DUTY_CYCLE * 100,
		      DC_MOTOR_MAX_DUTY_CYCLE * 100);

	if (motor_ops->regulate &&
	    !motor_ops->regulate(context, r, power, &duty_cycle)) {
		ev3_tm->regulated = true;
		ev3_tm->duty_cycle = duty_cycle;
		ev3_tm->duty_rest = 0;
		return;
	}

	/* the rest of the power comes with the next steps */
	if (r && ev3_tm->state == STATE_RUNNING)
		power += ev3_tm->duty_rest;
	duty_cycle = clamp(power / 100, -DC_MOTOR_MAX_DUTY_CYCLE,
			   DC_MOTOR_MAX_DUTY_CYCLE);
	ev3_tm->duty_rest = power % 100;
	if (r && !ev3_tm->regulated && duty_cycle == ev3_tm->duty_cycle)
		return;
	ev3_tm->regulated = false;

	if (duty_cycle > 0)
		motor_ops->set_command(context,
				       DC_MOTOR_INTERNAL_COMMAND_RUN_FORWARD);
	else
		motor_ops->set_command(context,
				       DC_MOTOR_INTERNAL_COMMAND_RUN_REVERSE);

	err = motor_ops->set_duty_cycle(context, abs(duty_cycle));
	if (err)
		dev_err_ratelimited(&ev3_tm->ldev->dev,
				    "Failed to set pwm duty cycle (%d)\n", err);

	ev3_tm->duty_cycle = duty_cycle;

}

/* note: must be called with ev3_tm->lock held */
static void legoev3_motor_finish(struct legoev3_motor_data *ev3_tm,
				 enum tm_stop_action action)
{
	const struct dc_motor_ops *motor_ops = ev3_tm->ldev->port->dc_motor_ops;
	void *dc_ctx = ev3_tm->ldev->port->context;

	ev3_tm->state = STATE_STOPPED;
	ev3_tm->stopping = false;
	ev3_tm->stalled = false;
	ev3_tm->duty_rest = 0;

	switch (action) {
	case TM_STOP_ACTION_HOLD:
		if (ev3_tm->reg.goal == TM_GOAL_NONE)
			tm_regulator_start(&ev3_tm->reg, ev3_tm->fine_position, 0);
		ev3_tm->reg.ref_speed = 0;
		ev3_tm->reg.goal = TM_GOAL_HOLD;
		return;
	case TM_STOP_ACTION_BRAKE:
		motor_ops->set_command(dc_ctx, DC_MOTOR_INTERNAL_COMMAND_BRAKE);
		break;
	default:
		WARN_ON(action != TM_STOP_ACTION_COAST);
		motor_ops->set_command(dc_ctx, DC_MOTOR_INTERNAL_COMMAND_COAST);
		break;
	}
	ev3_tm->reg.goal = TM_GOAL_NONE;
	ev3_tm->duty_cycle = 0;
	ev3_tm->regulated = false;
}

/* note: must be called with ev3_tm->lock held */
static void legoev3_motor_regulate(struct legoev3_motor_data *ev3_tm,
				   enum tm_goal goal)
{
	/* a movement continues smoothly in another one */
	if (ev3_tm->reg.goal == TM_GOAL_NONE) {
		tm_regulator_start(&ev3_tm->reg, ev3_tm->fine_position,
				   ev3_tm->fine_speed);
		ev3_tm->updated = ktime_get();
	}
	if (ev3_tm->state != STATE_RUNNING)
		ev3_tm->moved = ktime_get();
	ev3_tm->planned = 0;
	ev3_tm->reg.goal = goal;
	ev3_tm->stopping = false;
	ev3_tm->state = STATE_RUNNING;
}

static int legoev3_motor_stop(void *context, enum tm_stop_action action)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	/* slow down evenly; to hold a position is not possible in another way */
	if (ev3_tm->state == STATE_RUNNING &&
	    (action == TM_STOP_ACTION_HOLD || ev3_tm->ramp_down_ms)) {
		legoev3_motor_regulate(ev3_tm, TM_GOAL_SPEED);
		ev3_tm->reg.speed = 0;
		ev3_tm->stop_action = action;
		ev3_tm->stopping = true;
		return 0;
	}
	legoev3_motor_finish(ev3_tm, action);

	return 0;
}

static void legoev3_motor_set_ramp(void *context, int up_ms, int down_ms)
{
	struct legoev3_motor_data *ev3_tm = context;
	int max_speed = ev3_tm->tm.info->max_speed;
	int ramp_ms = ev3_tm->tm.info->legoev3_info.ramp_ms;

	guard(mutex)(&ev3_tm->lock);

	ev3_tm->ramp_down_ms = down_ms;
	ev3_tm->reg.accel = max(max_speed * 1000 / (up_ms ?: ramp_ms), 1);
	ev3_tm->reg.decel = max(max_speed * 1000 / (down_ms ?: ramp_ms), 1);
}

/**
 * legoev3_motor_reset - reinitialize driver to default values.
 *
 * @context: The motor data structure.
 */
static int legoev3_motor_reset(void *context)
{
	struct legoev3_motor_data *ev3_tm = context;
	const struct legoev3_motor_info *info = &ev3_tm->tm.info->legoev3_info;

	legoev3_motor_set_ramp(ev3_tm, 0, 0);

	guard(mutex)(&ev3_tm->lock);

	legoev3_motor_finish(ev3_tm, TM_STOP_ACTION_COAST);

	ev3_tm->position_offset = -ev3_tm->position;
	ev3_tm->reg.run = info->run;
	ev3_tm->reg.hold = info->hold;
	ev3_tm->reg.inertia_ms = info->inertia_ms;
	ev3_tm->reg.max_speed = ev3_tm->tm.info->max_speed;

	return 0;
};

/* note: must be called with ev3_tm->lock held */
static void update_stall(struct legoev3_motor_data *ev3_tm, ktime_t now)
{
	s64 still = ktime_ms_delta(now, ev3_tm->moved);

	if (ev3_tm->state != STATE_RUNNING)
		ev3_tm->stalled = false;
	else if (ev3_tm->reg.goal == TM_GOAL_NONE)
		ev3_tm->stalled = still > STALLED_MS;
	else	/* a slow motor also stands for a while between two counts */
		ev3_tm->stalled = still > STALLED_REGULATED_MS &&
				  (ev3_tm->reg.lagging ||
				   abs(ev3_tm->duty_cycle) >= STALLED_DUTY);
}

/* note: must be called with ev3_tm->lock held */
static void update_movement(struct legoev3_motor_data *ev3_tm, ktime_t now)
{
	bool late, arrived;

	if (ev3_tm->state != STATE_RUNNING ||
	    (ev3_tm->reg.goal != TM_GOAL_POSITION && !ev3_tm->stopping))
		return;

	if (!tm_regulator_plan_done(&ev3_tm->reg)) {
		ev3_tm->planned = 0;
		return;
	}
	if (!ev3_tm->planned)
		ev3_tm->planned = now;

	late = ktime_ms_delta(now, ev3_tm->planned) > LATE_MS;
	arrived = abs(ev3_tm->fine_speed) <= STOPPED_SPEED &&
		  (ev3_tm->stopping ||
		   abs(ev3_tm->reg.error) <= (late ? ARRIVED_LATE : ARRIVED));
	if (arrived || (ev3_tm->stopping && late))
		legoev3_motor_finish(ev3_tm, ev3_tm->stop_action);
}

/* note: must be called with ev3_tm->lock held */
static unsigned int legoev3_motor_state_flags(struct legoev3_motor_data *ev3_tm)
{
	unsigned int state = 0;

	if (ev3_tm->state == STATE_RUNNING) {
		state |= BIT(TM_STATE_RUNNING);
		if (ev3_tm->reg.goal != TM_GOAL_NONE && ev3_tm->reg.saturated)
			state |= BIT(TM_STATE_OVERLOADED);
		if (ev3_tm->stalled)
			state |= BIT(TM_STATE_STALLED);
		if (ev3_tm->reg.goal != TM_GOAL_NONE &&
		    ev3_tm->reg.ref_speed != (ev3_tm->reg.goal == TM_GOAL_SPEED ||
					      ev3_tm->reg.ref_speed >= 0 ?
					      ev3_tm->reg.speed : -ev3_tm->reg.speed))
			state |= BIT(TM_STATE_RAMPING);
	} else if (ev3_tm->reg.goal == TM_GOAL_HOLD) {
		state |= BIT(TM_STATE_HOLDING);
		if (ev3_tm->reg.saturated)
			state |= BIT(TM_STATE_OVERLOADED);
	}

	return state;
}

/* Called in process context at 100 Hz with new values from the tacho counter. */
static int legoev3_motor_tacho_cb(const void *data, void *p)
{
	struct legoev3_motor_data *ev3_tm = p;
	const int *values = data;
	unsigned int old_state;
	ktime_t now = ktime_get();

	guard(mutex)(&ev3_tm->lock);

	old_state = legoev3_motor_state_flags(ev3_tm);

	/* new tacho driver counts in 4x mode, but this driver expects 2x */
	if (ev3_tm->fine_position != values[0] * 500LL)
		ev3_tm->moved = now;
	ev3_tm->position = values[0] / 2;
	ev3_tm->fine_position = values[0] * 500LL;
	ev3_tm->fine_speed = values[1] * 500;

	if (ev3_tm->reg.goal != TM_GOAL_NONE) {
		u32 dt = clamp_t(s64, ktime_us_delta(now, ev3_tm->updated), 1000, 50000);
		int power = tm_regulator_update(&ev3_tm->reg, ev3_tm->fine_position,
						ev3_tm->fine_speed, dt);

		set_power(ev3_tm, &ev3_tm->reg, power);
	} else if (ev3_tm->state == STATE_RUNNING && ev3_tm->regulated) {
		/* without news from here the motor would stop */
		set_power(ev3_tm, NULL, ev3_tm->duty_cycle * 100);
	}
	ev3_tm->updated = now;

	update_stall(ev3_tm, now);
	update_movement(ev3_tm, now);

	if (legoev3_motor_state_flags(ev3_tm) != old_state)
		tacho_motor_state_changed(&ev3_tm->tm);

	return 0;
}

static int legoev3_motor_get_position(void *context, int *position)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	*position = ev3_tm->position + ev3_tm->position_offset;

	return 0;
}

static int legoev3_motor_set_position(void *context, int position)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	ev3_tm->position_offset = position - ev3_tm->position;

	return 0;
}

static int legoev3_motor_get_duty_cycle(void *context,
					int *duty_cycle)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	*duty_cycle = ev3_tm->duty_cycle;

	return 0;
}

static int legoev3_motor_run_unregulated(void *context, int duty_cycle)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	ev3_tm->reg.goal = TM_GOAL_NONE;
	ev3_tm->stopping = false;
	if (ev3_tm->state != STATE_RUNNING)
		ev3_tm->moved = ktime_get();
	set_power(ev3_tm, NULL, duty_cycle * 100);
	ev3_tm->state = STATE_RUNNING;

	return 0;
}

static int legoev3_motor_get_state(void *context)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	return legoev3_motor_state_flags(ev3_tm);
}

static int legoev3_motor_get_speed(void *context, int *speed)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	*speed = ev3_tm->fine_speed / 1000;

	return 0;
}

static int legoev3_motor_run_regulated(void *context, int speed)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	legoev3_motor_regulate(ev3_tm, TM_GOAL_SPEED);
	ev3_tm->reg.speed = speed * 1000;

	return 0;
}

static int legoev3_motor_run_to_pos(void *context, int pos, int speed,
				    enum tm_stop_action stop_action)
{
	struct legoev3_motor_data *ev3_tm = context;

	guard(mutex)(&ev3_tm->lock);

	legoev3_motor_regulate(ev3_tm, TM_GOAL_POSITION);
	ev3_tm->reg.speed = abs(speed) * 1000;
	ev3_tm->reg.target = ((s64)pos - ev3_tm->position_offset) * 1000;
	ev3_tm->stop_action = stop_action;

	return 0;
}

static unsigned legoev3_motor_get_stop_actions(void *context)
{
	return BIT(TM_STOP_ACTION_COAST) | BIT(TM_STOP_ACTION_BRAKE) |
		BIT(TM_STOP_ACTION_HOLD);
}

TM_PID_GET_FUNC(legoev3_motor, speed_Kp, legoev3_motor_data, reg.run.Kp);
TM_PID_SET_FUNC(legoev3_motor, speed_Kp, legoev3_motor_data, reg.run.Kp);
TM_PID_GET_FUNC(legoev3_motor, speed_Ki, legoev3_motor_data, reg.run.Ki);
TM_PID_SET_FUNC(legoev3_motor, speed_Ki, legoev3_motor_data, reg.run.Ki);
TM_PID_GET_FUNC(legoev3_motor, speed_Kd, legoev3_motor_data, reg.run.Kd);
TM_PID_SET_FUNC(legoev3_motor, speed_Kd, legoev3_motor_data, reg.run.Kd);
TM_PID_GET_FUNC(legoev3_motor, position_Kp, legoev3_motor_data, reg.hold.Kp);
TM_PID_SET_FUNC(legoev3_motor, position_Kp, legoev3_motor_data, reg.hold.Kp);
TM_PID_GET_FUNC(legoev3_motor, position_Ki, legoev3_motor_data, reg.hold.Ki);
TM_PID_SET_FUNC(legoev3_motor, position_Ki, legoev3_motor_data, reg.hold.Ki);
TM_PID_GET_FUNC(legoev3_motor, position_Kd, legoev3_motor_data, reg.hold.Kd);
TM_PID_SET_FUNC(legoev3_motor, position_Kd, legoev3_motor_data, reg.hold.Kd);

static const struct tacho_motor_ops legoev3_motor_ops = {
	.get_position		= legoev3_motor_get_position,
	.set_position		= legoev3_motor_set_position,

	.get_state		= legoev3_motor_get_state,
	.get_duty_cycle		= legoev3_motor_get_duty_cycle,
	.get_speed		= legoev3_motor_get_speed,

	.set_ramp		= legoev3_motor_set_ramp,
	.run_unregulated	= legoev3_motor_run_unregulated,
	.run_regulated		= legoev3_motor_run_regulated,
	.run_to_pos		= legoev3_motor_run_to_pos,
	.stop			= legoev3_motor_stop,
	.reset			= legoev3_motor_reset,

	.get_stop_actions	= legoev3_motor_get_stop_actions,

	.get_speed_Kp		= legoev3_motor_get_speed_Kp,
	.set_speed_Kp		= legoev3_motor_set_speed_Kp,
	.get_speed_Ki		= legoev3_motor_get_speed_Ki,
	.set_speed_Ki		= legoev3_motor_set_speed_Ki,
	.get_speed_Kd		= legoev3_motor_get_speed_Kd,
	.set_speed_Kd		= legoev3_motor_set_speed_Kd,

	.get_hold_Kp		= legoev3_motor_get_position_Kp,
	.set_hold_Kp		= legoev3_motor_set_position_Kp,
	.get_hold_Ki		= legoev3_motor_get_position_Ki,
	.set_hold_Ki		= legoev3_motor_set_position_Ki,
	.get_hold_Kd		= legoev3_motor_get_position_Kd,
	.set_hold_Kd		= legoev3_motor_set_position_Kd,
};

static int legoev3_motor_probe(struct lego_device *ldev)
{
	struct legoev3_motor_data *ev3_tm;
	int err;

	if (WARN_ON(!ldev->port->dc_motor_ops))
		return -EINVAL;
	if (WARN_ON(!ldev->entry_id))
		return -EINVAL;

	ev3_tm = devm_kzalloc(&ldev->dev, sizeof(*ev3_tm), GFP_KERNEL);
	if (!ev3_tm)
		return -ENOMEM;

	ev3_tm->cb_buffers = iio_channel_get_all_cb(&ldev->dev,
						    legoev3_motor_tacho_cb,
						    ev3_tm);
	if (IS_ERR(ev3_tm->cb_buffers))
		return dev_err_probe(&ldev->dev, PTR_ERR(ev3_tm->cb_buffers),
				     "failed to get iio callback buffers\n");

	ev3_tm->ldev = ldev;

	ev3_tm->tm.driver_name = ldev->entry_id->name;
	ev3_tm->tm.address = ldev->port->address;
	ev3_tm->tm.ops = &legoev3_motor_ops;
	ev3_tm->tm.info = &ev3_motor_defs[ldev->entry_id->driver_data];
	ev3_tm->tm.context = ev3_tm;
	ev3_tm->tm.reports_state = true;

	dev_set_drvdata(&ldev->dev, ev3_tm);

	mutex_init(&ev3_tm->lock);

	/* userspace can send commands as soon as the motor is registered */
	legoev3_motor_reset(ev3_tm);

	err = register_tacho_motor(&ev3_tm->tm, &ldev->dev);
	if (err)
		goto err_release_cb_buffers;

	err = iio_channel_start_all_cb(ev3_tm->cb_buffers);
	if (err) {
		dev_err(&ldev->dev, "failed to start the tacho counter (%d)\n", err);
		goto err_unregister_motor;
	}

	return 0;

err_unregister_motor:
	unregister_tacho_motor(&ev3_tm->tm);
err_release_cb_buffers:
	iio_channel_release_all_cb(ev3_tm->cb_buffers);

	return err;
}

static void legoev3_motor_remove(struct lego_device *ldev)
{
	struct legoev3_motor_data *ev3_tm = dev_get_drvdata(&ldev->dev);

	iio_channel_stop_all_cb(ev3_tm->cb_buffers);
	unregister_tacho_motor(&ev3_tm->tm);
	iio_channel_release_all_cb(ev3_tm->cb_buffers);
}

static const struct lego_device_id legoev3_motor_driver_id_table[] = {
	LEGO_DEVICE_ID(LEGO_NXT_MOTOR),
	LEGO_DEVICE_ID(LEGO_EV3_LARGE_MOTOR),
	LEGO_DEVICE_ID(LEGO_EV3_MEDIUM_MOTOR),
	LEGO_DEVICE_ID(ACT_L12_EV3_50),
	LEGO_DEVICE_ID(ACT_L12_EV3_100),
	{ }
};

/* TODO: Make this a bus driver attribute instead so it is present for all drivers on the lego bus */
static ssize_t driver_names_show(struct device_driver *drv, char *buf)
{
	const struct lego_device_id *id;
	int len = 0;

	for (id = legoev3_motor_driver_id_table; id->name[0]; id++)
		len = lego_sysfs_emit_name(buf, len, id->name);

	return lego_sysfs_emit_end(buf, len);
}

static DRIVER_ATTR_RO(driver_names);

static struct attribute *legoev3_motor_attrs[] = {
	&driver_attr_driver_names.attr,
	NULL
};

ATTRIBUTE_GROUPS(legoev3_motor);

static struct lego_device_driver legoev3_motor_driver = {
	.probe	= legoev3_motor_probe,
	.remove	= legoev3_motor_remove,
	.driver = {
		.name	= "legoev3-motor",
		.owner	= THIS_MODULE,
		.groups	= legoev3_motor_groups,
	},
	.id_table = legoev3_motor_driver_id_table,
};
lego_device_driver(legoev3_motor_driver);

MODULE_DESCRIPTION("Motor driver for LEGO MINDSTORMS EV3");
MODULE_AUTHOR("Ralph Hempel <rhempel@hempeldesigngroup.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS("lego:legoev3-motor");
