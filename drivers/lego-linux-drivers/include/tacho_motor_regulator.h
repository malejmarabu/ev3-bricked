/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Motor regulator that follows a planned movement
 *
 * Copyright (C) 2026 the BRICKED developers
 */

#ifndef __LINUX_TACHO_MOTOR_REGULATOR_H
#define __LINUX_TACHO_MOTOR_REGULATOR_H

#ifdef __KERNEL__
#include <linux/types.h>
#endif

/**
 * struct tm_gains - strength of the regulation
 * @Kp: 1/10000 % of power for an error of 1 tacho count
 * @Ki: 1/10000 % of power for an error of 1 tacho count that lasts 1 second
 * @Kd: 1/10000 % of power for an error of the speed of 1 tacho count per second
 */
struct tm_gains {
	int Kp;
	int Ki;
	int Kd;
};

enum tm_goal {
	TM_GOAL_NONE,		/* not regulated */
	TM_GOAL_SPEED,		/* keep a speed */
	TM_GOAL_POSITION,	/* go to a position */
	TM_GOAL_HOLD,		/* stay at a position */
};

/* The movement is smoothed over this many steps, in both directions 25 ms at 100 Hz. */
#define TM_SMOOTH 6

/**
 * struct tm_point - a moment of a movement
 * @pos: position
 * @speed: speed
 */
struct tm_point {
	s64 pos;
	s32 speed;
};

/**
 * struct tm_regulator - state of the regulation of one motor
 * @run: gains while the motor moves
 * @hold: gains while it holds a position
 * @max_speed: speed at full power, in counts per second
 * @inertia_ms: how long full power takes to reach about 2/3 of @max_speed
 * @goal: what the motor does now
 * @speed: wanted speed, always positive for TM_GOAL_POSITION
 * @target: wanted position
 * @accel: acceleration in counts per second squared
 * @decel: the same for slowing down
 * @plan: the planned movement, with sharp changes of the acceleration
 * @recent: the last steps of the plan
 * @step: where in @recent the next one belongs
 * @ref_pos: where the motor should be now
 * @ref_speed: how fast it should go now
 * @integral: correction of constant loads, in 1/10^7 %
 * @base: power without the correction of @error and of the speed, in 1/10^7 %
 * @error: how far the motor is from @ref_pos
 * @saturated: full power is not enough
 * @lagging: the plan waits for the motor
 *
 * Positions are in 1/1000 of a tacho count, speeds in 1/1000 count per second.
 */
struct tm_regulator {
	struct tm_gains run;
	struct tm_gains hold;
	int max_speed;
	int inertia_ms;

	enum tm_goal goal;
	s32 speed;
	s64 target;
	s32 accel;
	s32 decel;

	struct tm_point plan;
	struct tm_point recent[TM_SMOOTH];
	int step;
	s64 ref_pos;
	s32 ref_speed;
	s64 integral;
	s32 base;
	s32 error;
	bool saturated;
	bool lagging;
};

void tm_regulator_start(struct tm_regulator *r, s64 pos, s32 speed);
int tm_regulator_update(struct tm_regulator *r, s64 pos, s32 speed, u32 dt_us);
bool tm_regulator_plan_done(const struct tm_regulator *r);

#endif /* __LINUX_TACHO_MOTOR_REGULATOR_H */
