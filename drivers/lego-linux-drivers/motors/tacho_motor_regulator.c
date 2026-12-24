// SPDX-License-Identifier: GPL-2.0-only
/*
 * Motor regulator that follows a planned movement
 *
 * Copyright (C) 2026 the BRICKED developers
 *
 * A plan says where the motor should be and how fast it should go at every
 * moment. It speeds up and slows down evenly and ends exactly at the target. The
 * power is mostly computed from the plan; the measured position and speed only
 * correct it. The motor therefore starts and stops without jerks, does not run
 * past the target and keeps the average speed exactly, whatever the load is.
 *
 * The motor follows the average of the last steps of the plan. It gets to the same
 * place, but the acceleration grows and falls gradually. A target that changes a
 * little all the time, like the one from a joystick under a finger, would otherwise
 * mean full acceleration there and back.
 *
 * test/regulator.c compiles this file for a computer with a model of a motor.
 */

#ifdef __KERNEL__
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/math64.h>
#include <linux/minmax.h>
#include <linux/time64.h>
#endif

#include <tacho_motor_regulator.h>

#define FULL_POWER	(100LL * 10000 * 1000)	/* 100 %, in 1/10^7 % */
#define FRICTION	(FULL_POWER / 25)	/* power that only turns the gears */
#define MAX_BASE	(2 * FULL_POWER)
#define STEP_US		10000			/* the usual time between updates */
#define HOLD_TOLERANCE	1000			/* 1 count */

/**
 * tm_regulator_start - start from what the motor does now
 * @r: the regulator
 * @pos: measured position
 * @speed: measured speed
 *
 * Not needed between two regulated movements, they continue smoothly.
 */
void tm_regulator_start(struct tm_regulator *r, s64 pos, s32 speed)
{
	r->plan.pos = pos;
	r->plan.speed = speed;
	for (int i = 0; i < TM_SMOOTH; i++)
		r->recent[i] = r->plan;
	r->ref_pos = pos;
	r->ref_speed = speed;
	r->integral = 0;
	r->error = 0;
	r->saturated = false;
	r->lagging = false;
}
EXPORT_SYMBOL_GPL(tm_regulator_start);

/**
 * tm_regulator_plan_done - is the planned movement at its end?
 * @r: the regulator
 *
 * The motor itself can still be a moment behind.
 */
bool tm_regulator_plan_done(const struct tm_regulator *r)
{
	switch (r->goal) {
	case TM_GOAL_SPEED:
		return r->plan.speed == r->speed && r->ref_speed == r->speed;
	case TM_GOAL_POSITION:
		return r->plan.pos == r->target && !r->plan.speed &&
		       r->ref_pos == r->target && !r->ref_speed;
	default:
		return true;
	}
}
EXPORT_SYMBOL_GPL(tm_regulator_plan_done);

/*
 * The highest speed at the end of this step that still allows to stop at the
 * target, when the step starts with the speed @old towards it. Negative when even
 * the end of the step is too late.
 */
static s32 tm_regulator_limit(const struct tm_regulator *r, s64 distance, s32 old, u32 dt)
{
	s64 half = div_s64((s64)r->decel * dt, 2000);	/* speed lost in half of a step */
	s64 left = distance - div_s64((s64)old * dt, 2 * USEC_PER_SEC);

	if (left <= 0)
		return -1;
	return (s64)int_sqrt64(half * half + 2000LL * r->decel * left) - half;
}

/* Moves the plan by @dt microseconds. */
static void tm_regulator_plan(struct tm_regulator *r, u32 dt)
{
	s32 up = max_t(s32, div_s64((s64)r->accel * dt, 1000), 1);
	s32 down = max_t(s32, div_s64((s64)r->decel * dt, 1000), 1);
	s32 old = r->plan.speed, wanted = r->speed, sign = 1, new;

	if (r->goal == TM_GOAL_HOLD)
		return;

	/* compute as if the motor went forward */
	if (r->goal == TM_GOAL_POSITION) {
		if (r->plan.pos == r->target && !r->plan.speed)
			return;
		if (r->target < r->plan.pos)
			sign = -1;
	} else if (wanted < 0 || (!wanted && old < 0)) {
		sign = -1;
		wanted = -wanted;
	}
	old *= sign;

	if (r->goal == TM_GOAL_POSITION && old >= 0) {
		s64 distance = abs(r->target - r->plan.pos);
		s32 limit = tm_regulator_limit(r, distance, old, dt);

		if (limit <= down && old <= 2 * down) {
			/* the last step ends at the target */
			r->plan.pos = r->target;
			r->plan.speed = 0;
			return;
		}
		wanted = min(wanted, max(limit, 0));
	}

	if (old < 0)
		new = min(old + down, 0);	/* the other way, stop first */
	else if (wanted > old)
		new = min(old + up, wanted);
	else
		new = max(old - down - down / 4, wanted);

	r->plan.pos += sign * div_s64(((s64)old + new) * dt, 2 * USEC_PER_SEC);
	r->plan.speed = sign * new;
}

/* Makes the average of the last steps of the plan. */
static void tm_regulator_smooth(struct tm_regulator *r)
{
	s64 pos = 0, speed = 0;

	r->recent[r->step] = r->plan;
	r->step = (r->step + 1) % TM_SMOOTH;
	for (int i = 0; i < TM_SMOOTH; i++) {
		pos += r->recent[i].pos - r->plan.pos;
		speed += r->recent[i].speed;
	}
	r->ref_pos = r->plan.pos + div_s64(pos, TM_SMOOTH);
	r->ref_speed = div_s64(speed, TM_SMOOTH);
}

/* Moves the plan together with its last steps. */
static void tm_regulator_shift(struct tm_regulator *r, s64 pos, s32 speed)
{
	for (int i = 0; i < TM_SMOOTH; i++) {
		r->recent[i].pos += pos;
		r->recent[i].speed += speed;
	}
	r->plan.pos += pos;
	r->plan.speed += speed;
	r->ref_pos += pos;
	r->ref_speed += speed;
}

/**
 * tm_regulator_update - compute the power for the motor
 * @r: the regulator
 * @pos: measured position
 * @speed: measured speed
 * @dt_us: time since the last update
 *
 * Return: the power in 1/100 %, from -10000 to 10000.
 */
int tm_regulator_update(struct tm_regulator *r, s64 pos, s32 speed, u32 dt_us)
{
	const struct tm_gains *k = r->goal == TM_GOAL_HOLD ? &r->hold : &r->run;
	s32 max_lag = div_s64(FULL_POWER, max(k->Kp, 1));
	bool resting = r->goal == TM_GOAL_HOLD;
	s32 old_speed = r->ref_speed;
	s64 error, power, base;
	u32 steps, i;

	if (r->goal == TM_GOAL_NONE)
		return 0;

	/* the average needs steps of the same length, also when this one came late */
	for (steps = max(DIV_ROUND_CLOSEST(dt_us, STEP_US), 1U), i = 0; i < steps; i++) {
		tm_regulator_plan(r, dt_us / steps);
		tm_regulator_smooth(r);
	}

	/*
	 * When the motor is too weak for the plan, the plan waits. Otherwise the
	 * motor would later rush to catch up.
	 */
	error = r->ref_pos - pos;
	r->lagging = false;
	if (!resting && abs(error) > max_lag) {
		s32 slower = r->ref_speed;

		r->lagging = true;
		error = clamp_t(s64, error, -max_lag, max_lag);
		/* slow down in time from the speed that the motor really has */
		if (r->goal == TM_GOAL_POSITION && error > 0 && r->ref_speed > 0)
			slower = clamp(slower, 0, max(speed, 0) + r->max_speed * 50);
		else if (r->goal == TM_GOAL_POSITION && error < 0 && r->ref_speed < 0)
			slower = clamp(slower, min(speed, 0) - r->max_speed * 50, 0);
		if (!tm_regulator_plan_done(r) || r->goal == TM_GOAL_SPEED)
			tm_regulator_shift(r, pos + error - r->ref_pos, slower - r->ref_speed);
	}
	r->error = clamp_t(s64, error, -max_lag, max_lag);

	power = div_s64(FULL_POWER / 1000 * r->ref_speed, r->max_speed);
	if (r->ref_speed)
		power += r->ref_speed > 0 ? FRICTION : -FRICTION;
	/* more power to speed up, less to slow down */
	power += div_s64(div_s64(FULL_POWER / 1000 * (r->ref_speed - old_speed), r->max_speed)
			 * r->inertia_ms * 1000, max(dt_us, 1U));
	base = power;
	power += (s64)k->Kp * r->error;
	power += (s64)k->Kd * (r->ref_speed - speed);

	/*
	 * Friction would keep a resting motor a bit away from the target; the
	 * correction stops before it starts to push the motor there and back.
	 */
	if (!r->lagging && !(resting && abs(r->error) <= HOLD_TOLERANCE)) {
		s64 step = div_s64((s64)k->Ki * r->error * dt_us, USEC_PER_SEC);
		s64 sum = power + r->integral;

		/* not when there is no more power to give */
		if (!(sum >= FULL_POWER && step > 0) && !(sum <= -FULL_POWER && step < 0))
			r->integral = clamp_t(s64, r->integral + step, -FULL_POWER, FULL_POWER);
	}
	power += r->integral;
	r->base = clamp_t(s64, base + r->integral, -MAX_BASE, MAX_BASE);

	r->saturated = abs(power) >= FULL_POWER;
	power = clamp_t(s64, power, -FULL_POWER, FULL_POWER);

	return div_s64(power, FULL_POWER / 10000);
}
EXPORT_SYMBOL_GPL(tm_regulator_update);
