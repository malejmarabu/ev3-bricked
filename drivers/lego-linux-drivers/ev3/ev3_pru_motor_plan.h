/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What the PRU gets from the regulator in Linux
 *
 * Copyright (C) 2026 the BRICKED developers
 */

#ifndef __EV3_PRU_MOTOR_PLAN_H
#define __EV3_PRU_MOTOR_PLAN_H

#include <ev3_pru_motor.h>
#include <tacho_motor_regulator.h>

/* The PRU has almost no delay, so it can correct errors more than Linux: 3/2 of the gains. */
#define EV3_PRU_GAIN(x)	((s64)max((x), 0) * 3 / 2)

/**
 * ev3_pru_motor_plan - make a command for the PRU from the last step of the regulator
 * @cmd: the command, without @seq
 * @r: the regulator, positions are in 1/500 of a count of the PRU
 * @forward: direction of the pins
 */
static inline void ev3_pru_motor_plan(struct ev3_pru_motor_cmd *cmd,
				      const struct tm_regulator *r, bool forward)
{
	const struct tm_gains *k = r->goal == TM_GOAL_HOLD ? &r->hold : &r->run;
	s64 kp = EV3_PRU_GAIN(k->Kp), kd = EV3_PRU_GAIN(k->Kd);

	/* only the lowest 32 bits, the PRU looks at the difference */
	cmd->ref = (s32)(u32)div_s64(r->ref_pos * 65536, 500);
	cmd->step = div_s64((s64)r->ref_speed * 65536, 500 * 1000);
	cmd->base = div_s64((s64)r->base * EV3_PRU_MOTOR_FULL, 1000000000);
	/* 1/10000 % for 1/1000 of 2 counts -> 1/65536 * 1/8 for 1 count */
	cmd->kp = min_t(s64, div_s64(kp * EV3_PRU_MOTOR_FULL * 8, 2 * 1000000), 65535);
	/* for 2 counts per second -> 1/256 for 1/4096 count per ms */
	cmd->kd = min_t(s64, div_s64(kd * EV3_PRU_MOTOR_FULL / 4096 * 256, 2 * 1000), 65535);
	/* a bigger error than for full power makes no difference */
	cmd->max_error = min_t(s64, div_s64(1000000LL * 2 * 256, max_t(s32, kp, 1)), 65535);
	cmd->direction = forward ? 1 : -1;
}

#endif /* __EV3_PRU_MOTOR_PLAN_H */
