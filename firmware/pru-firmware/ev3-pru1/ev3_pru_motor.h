/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
/*
 * Fast regulation of the motors of LEGO MINDSTORMS EV3 in PRU1
 *
 * Copyright (C) 2026 the BRICKED developers
 *
 * Linux plans the movement 100 times per second. It sends where the motor shall be,
 * how fast it shall go and the power that this needs. The PRU looks 1000 times per
 * second at what the motor really does and corrects the power. When Linux has no
 * time for a while, the movement goes on; when Linux is dead, the motor stops.
 *
 * The PRU changes only the power. The direction is in GPIO registers that have no
 * way to change one pin without the others, so it can be changed only by Linux.
 *
 * This file is the same in firmware/pru-firmware/ev3-pru1 and in
 * drivers/lego-linux-drivers/include, tests run it on a computer. The compiler for
 * the PRU has 32 bits in an int. There is no multiplication and no division, and
 * shifts of negative numbers are slow.
 */

#ifndef __EV3_PRU_MOTOR_H
#define __EV3_PRU_MOTOR_H

#define EV3_PRU_MOTOR_MAGIC	0x4d525033	/* changes together with the structs */
#define EV3_PRU_MOTORS_OFFSET	0x2400		/* from the data of the encoders */
#define EV3_PRU_MOTOR_NUM	4
#define EV3_PRU_MOTOR_RING	256		/* must be power of 2! */

#define EV3_PRU_MOTOR_FULL	65536		/* 100 % of power */
#define EV3_PRU_MOTOR_TICK	24000		/* 1 ms of the timer */
#define EV3_PRU_MOTOR_TIMEOUT	100		/* ms without Linux */

/**
 * struct ev3_pru_motor_cmd - what a motor shall do, written by Linux
 * @seq: odd while Linux writes the rest. A new even number is a new command.
 * @ref: where the motor shall be now, in 1/65536 of a count
 * @step: change of @ref in 1 ms
 * @base: power for this movement without any error
 * @kp: 1/8 of power for an error of 1 count
 * @kd: 1/256 of power for an error of the speed of 1/4096 count per ms
 * @max_error: a bigger error is not corrected more, in 1/256 of a count
 * @direction: how Linux has set the pins: 1, -1 or 0 when the PRU shall not touch
 *	the motor
 */
struct ev3_pru_motor_cmd {
	unsigned int seq;
	int ref;
	int step;
	int base;
	unsigned short kp;
	unsigned short kd;
	unsigned short max_error;
	short direction;
};

/**
 * struct ev3_pru_motor_state - written by the PRU
 * @ack: the last command that is in use
 * @power: power of the motor, negative backwards
 */
struct ev3_pru_motor_state {
	unsigned int ack;
	int power;
};

struct ev3_pru_motors {
	unsigned int magic;
	unsigned int late;	/* how many times a motor was stopped because of no commands */
	struct ev3_pru_motor_cmd cmd[EV3_PRU_MOTOR_NUM];
	struct ev3_pru_motor_state state[EV3_PRU_MOTOR_NUM];
};

/* ---- the regulation, for the PRU and for tests */

#ifdef EV3_PRU_MOTOR_CODE

struct ev3_pru_motor {
	struct ev3_pru_motor_cmd cmd;
	unsigned int time;	/* of the last step */
	unsigned int age;	/* ms since the last command */
};

static unsigned int ev3_pru_mul(unsigned int a, unsigned int b)
{
	unsigned int sum = 0;

	for (; b; b >>= 1, a <<= 1)
		if (b & 1)
			sum += a;
	return sum;
}

static unsigned int ev3_pru_div(unsigned int a, unsigned int b)
{
	unsigned int rest = 0;
	unsigned char i;

	/* b must be smaller than 1 << 31 */
	for (i = 0; i < 32; i++) {
		rest = rest << 1 | a >> 31;
		a <<= 1;
		if (rest >= b) {
			rest -= b;
			a |= 1;
		}
	}
	return a;
}

/* Speed in 1/4096 count per ms from the last counts, like in the driver but quicker. */
static int ev3_pru_motor_speed(volatile unsigned int *position, volatile unsigned int *timestamp,
			       unsigned int head, unsigned int now)
{
	unsigned int pos = position[head], time = timestamp[head], elapsed, counts, speed;
	unsigned int x = 0;
	int diff;

	/* tacho counts are not equidistant, only every fourth is */
	do {
		unsigned int tail;

		x += 4;
		tail = (head - x) & (EV3_PRU_MOTOR_RING - 1);
		diff = pos - position[tail];
		elapsed = time - timestamp[tail];
		if (!diff)
			return 0;
	} while (elapsed < 4 * EV3_PRU_MOTOR_TICK && x < 16);

	counts = diff < 0 ? -diff : diff;
	/* the next count should have come long ago, so the motor slows down */
	if (ev3_pru_mul(now - time, counts) > elapsed << 1) {
		counts = 2;
		elapsed = now - time;
	}
	elapsed >>= 4;
	if (!elapsed)
		return 0;
	speed = ev3_pru_div(ev3_pru_mul(EV3_PRU_MOTOR_TICK * (4096 / 16), counts), elapsed);

	return diff < 0 ? -(int)speed : (int)speed;
}

static int ev3_pru_motor_gain(int value, unsigned int cut, unsigned int limit,
			      unsigned int gain, unsigned int shift)
{
	unsigned int size = value < 0 ? -value : value;

	size >>= cut;
	if (size > limit)
		size = limit;
	size = ev3_pru_mul(size, gain) >> shift;

	return value < 0 ? -(int)size : (int)size;
}

/* Takes a new command, but not one that Linux just writes. */
static void ev3_pru_motor_take(struct ev3_pru_motor *m, volatile struct ev3_pru_motor_cmd *cmd)
{
	struct ev3_pru_motor_cmd next;

	next.seq = cmd->seq;
	if (next.seq & 1)
		return;
	next.ref = cmd->ref;
	next.step = cmd->step;
	next.base = cmd->base;
	next.kp = cmd->kp;
	next.kd = cmd->kd;
	next.max_error = cmd->max_error;
	next.direction = cmd->direction;
	if (cmd->seq != next.seq)
		return;
	m->cmd = next;
	m->age = 0;
}

/* One step of the regulation. Returns the power in the direction of the pins. */
static unsigned int ev3_pru_motor_step(struct ev3_pru_motor *m, unsigned int position, int speed)
{
	int power = m->cmd.base;

	if (m->age >= EV3_PRU_MOTOR_TIMEOUT)
		return 0;

	power += ev3_pru_motor_gain(m->cmd.ref - (int)(position << 16), 8, m->cmd.max_error, m->cmd.kp, 11);
	power += ev3_pru_motor_gain((m->cmd.step - (speed << 4)), 4, 32767, m->cmd.kd, 8);
	if (m->cmd.direction < 0)
		power = -power;
	if (power <= 0)
		return 0;	/* brakes, until Linux changes the direction */
	return power > EV3_PRU_MOTOR_FULL ? EV3_PRU_MOTOR_FULL : power;
}

#endif /* EV3_PRU_MOTOR_CODE */

#endif /* __EV3_PRU_MOTOR_H */
