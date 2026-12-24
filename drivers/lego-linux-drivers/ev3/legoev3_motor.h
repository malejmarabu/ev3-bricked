/*
 * Motor driver for LEGO MINDSTORMS LEGOEV3
 *
 * Copyright (C) 2015 David Lechner <david@lechnology.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.

 * This program is distributed "as is" WITHOUT ANY WARRANTY of any
 * kind, whether express or implied; without even the implied warranty
 * of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#ifndef __LEGOEV3_MOTOR_H
#define __LEGOEV3_MOTOR_H

#include <dc_motor_class.h>
#include <tacho_motor_regulator.h>

/**
 * struct legoev3_motor_info - motor parameter data specific to the legoev3
 *	driver implementation
 *
 * @run: Strength of the regulation while the motor moves.
 * @hold: Strength of the regulation while it holds a position.
 * @inertia_ms: How long full power takes to reach about 2/3 of the full speed.
 * @ramp_ms: Time from 0 to the maximum speed when the user does not set any.
 */
struct legoev3_motor_info {
	struct tm_gains run;
	struct tm_gains hold;
	int inertia_ms;
	int ramp_ms;
};

#endif /* __LEGOEV3_MOTOR_H */
