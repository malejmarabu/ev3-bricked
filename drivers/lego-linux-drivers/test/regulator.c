// SPDX-License-Identifier: GPL-2.0-only
/*
 * Runs the motor regulator on a computer with a model of a motor.
 *
 * gcc -O2 -Iinclude test/regulator.c -lm -o regulator && ./regulator [old|trace]
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t s32; typedef int64_t s64; typedef uint32_t u32; typedef uint64_t u64;
#define USEC_PER_SEC 1000000LL
#define EXPORT_SYMBOL_GPL(x)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define max_t(t, a, b) ((t)max((t)(a), (t)(b)))
#define DIV_ROUND_CLOSEST(a, b) (((a) + (b) / 2) / (b))
#define clamp(v, lo, hi) (min(max((v), (lo)), (hi)))
#define clamp_t(t, v, lo, hi) ((t)min(max((t)(v), (t)(lo)), (t)(hi)))
#define abs(x) ((x) < 0 ? -(x) : (x))
static s64 div_s64(s64 a, s32 b) { return a / b; }
static u32 int_sqrt64(u64 x) { return (u32)sqrt((double)x); }
#include "../motors/tacho_motor_regulator.c"

/* the constants from motors/ev3_motor_defs.c */
struct type { struct tm_gains run, hold; int max_speed, inertia; };
static const struct type large = {{60000, 10000, 3500}, {45000, 100000, 3000}, 1050, 130};
static const struct type medium = {{25000, 30000, 900}, {25000, 60000, 800}, 1560, 60};

/* speed at full power, time constant, dry friction in % of power */
struct model { const char *name; const struct type *type; double speed, tau, friction, load, accel, limit; };
static const struct model models[] = {
	{"free, full battery",       &large, 1050, 0.06, 4, 0, 2000, 3},
	{"free, weak battery",       &large, 800, 0.06, 5, 0, 2000, 3},
	{"robot",                    &large, 920, 0.20, 8, 0, 2000, 3},
	{"heavy robot",              &large, 850, 0.45, 12, 0, 1000, 10},
	{"heavy robot, fast start",  &large, 850, 0.45, 12, 0, 2000, 20},
	{"arm with a weight",        &large, 900, 0.15, 6, 15, 2000, 3},
	{"medium, very light",       &medium, 1600, 0.02, 4, 0, 3120, 3},
	{"medium, free",             &medium, 1500, 0.03, 6, 0, 3120, 3},
	{"medium, weak battery",     &medium, 1200, 0.045, 10, 0, 3120, 3},
	{"medium with a load",       &medium, 1400, 0.10, 10, 0, 3120, 5},
};

/* the PRU writes down the time of every step of the encoder */
struct motor { double pos, speed, t, edge_t[256]; int edge_p[256], n, last; const struct model *m; };

static double rnd(void) { return rand() / (double)RAND_MAX; }

static void encoder_step(struct motor *s)
{
	int p = (int)floor(s->pos * 2);

	if (p == s->last && s->t - s->edge_t[s->n % 256] < 0.05)
		return;
	s->last = p;
	s->n++;
	s->edge_p[s->n % 256] = p;
	s->edge_t[s->n % 256] = s->t;
}

static void motor_run(struct motor *s, double duty, double time)
{
	const double h = 0.00005, f = s->m->friction, force = duty - s->m->load;

	for (; time > 0; time -= h, s->t += h) {
		if (fabs(s->speed) < 2 && fabs(force) <= f) {
			s->speed = 0;
		} else {
			double drive = force - copysign(f, s->speed ? s->speed : force);
			double v = s->speed + (drive / 100 * s->m->speed - s->speed) / s->m->tau * h;

			s->speed = v * s->speed < 0 && fabs(force) <= f ? 0 : v;
			s->pos += s->speed * h;
		}
		encoder_step(s);
	}
}

static s64 encoder(const struct motor *s) { return (s64)s->last * 500; }

/* the same as ev3_pru_tacho_get_freq() */
static s32 speedometer(const struct motor *s)
{
	int head = s->n % 256, tail, x = 0;

	do {
		x += 4;
		tail = (s->n - x + 256 * 256) % 256;
		if (s->edge_p[head] == s->edge_p[tail])
			return 0;
	} while (s->edge_t[head] - s->edge_t[tail] < 0.02 && x < 64);
	return (s32)((s->edge_p[head] - s->edge_p[tail]) / (s->edge_t[head] - s->edge_t[tail]) * 500);
}

/* what the driver did before */
static int old_mode, trace;
struct old { double pos_sp, sp, integral, prev; bool hold; };

struct result { double overshoot, error, time, jerk, hunting, peak; };

static struct result test(const struct model *m, double distance, double speed, double accel)
{
	struct motor s = {.m = m};
	struct tm_regulator r = {.run = m->type->run, .hold = m->type->hold, .max_speed = m->type->max_speed, .inertia_ms = m->type->inertia,
		.goal = TM_GOAL_POSITION, .speed = speed * 1000, .target = distance * 1000, .accel = accel, .decel = accel};
	struct old o = {.pos_sp = distance, .sp = speed};
	struct result x = {0};
	double duty = 0, last_duty = 0, rest_min = 1e9, rest_max = -1e9, carry = 0, planned = 0;
	int settled = 0;

	motor_run(&s, 0, 0.5);
	double start = s.pos, t0 = s.t;
	tm_regulator_start(&r, encoder(&s), 0);
	if (m->load) r.integral = (s64)(m->load * 1e7);
	r.target += encoder(&s); o.pos_sp += start;
	while (s.t - t0 < distance / speed + 3) {
		double dt = 0.01 + 0.0015 * (rnd() - 0.5), before = s.speed;
		motor_run(&s, duty, dt);
		s64 p = encoder(&s); s32 v = speedometer(&s);
		if (!old_mode) {
			double power = tm_regulator_update(&r, p, v, (u32)(dt * 1e6)) / 100.0 + carry;
			duty = floor(power); carry = r.goal == TM_GOAL_HOLD ? 0 : power - duty;
			/* the driver is content with 3 counts after a while */
			if (!tm_regulator_plan_done(&r)) planned = s.t;
			if (r.goal == TM_GOAL_POSITION && tm_regulator_plan_done(&r) &&
			    abs(r.error) <= (s.t - planned > 0.3 ? 3000 : 1000)) {
				if (!settled++) x.time = s.t - t0;
				r.goal = TM_GOAL_HOLD;
			}
		} else {
			int pos = (int)(p / 1000), sp = v / 1000;
			double err = o.hold ? o.pos_sp - pos : o.sp - sp;
			o.integral += err;
			duty = trunc(o.hold ? err * 8 : err * 0.1 + o.integral * 0.006);
			if (fabs(duty) > 100) o.integral -= err;
			duty = clamp_t(double, duty, -100, 100);
			if (!o.hold && pos >= o.pos_sp) { o.hold = true; if (!settled++) x.time = s.t - t0; }
		}
		if (trace) printf("%.3f pos %.1f ref %.1f speed %.0f ref %.0f duty %.0f int %.1f\n", s.t - t0, s.pos - start, (r.ref_pos - encoder(&s)) / 1000.0 + s.pos - start, s.speed, r.ref_speed / 1000.0, duty, r.integral / 1e7);
		x.overshoot = max(x.overshoot, s.pos - start - distance);
		x.jerk = max(x.jerk, fabs(duty - last_duty));
		x.peak = max(x.peak, fabs(s.speed - before) / dt);
		last_duty = duty;
		if (s.t - t0 > distance / speed + 2) { rest_min = min(rest_min, s.pos); rest_max = max(rest_max, s.pos); }
	}
	x.error = s.pos - start - distance;
	x.hunting = rest_max - rest_min;
	return x;
}

/* how much the power changes while the motor keeps a speed, in % */
static double shaking(const struct model *m, double speed)
{
	struct motor s = {.m = m};
	struct tm_regulator r = {.run = m->type->run, .hold = m->type->hold, .max_speed = m->type->max_speed,
		.inertia_ms = m->type->inertia, .goal = TM_GOAL_SPEED, .speed = speed * 1000, .accel = m->accel, .decel = m->accel};
	double duty = 0, carry = 0, low = 1e9, high = -1e9;

	motor_run(&s, 0, 0.5);
	tm_regulator_start(&r, encoder(&s), 0);
	while (s.t < 4) {
		double dt = 0.01 + 0.0015 * (rnd() - 0.5), power;

		motor_run(&s, duty, dt);
		power = tm_regulator_update(&r, encoder(&s), speedometer(&s), (u32)(dt * 1e6)) / 100.0 + carry;
		duty = trunc(power);
		carry = power - duty;
		if (s.t > 2.5) { low = min(low, duty); high = max(high, duty); }
	}
	return high - low;
}

/*
 * Somebody drives with a joystick: the target changes all the time and the finger
 * shakes. The app sends it in uneven intervals. Speeds have a ramp of 50 ms and
 * positions 100 ms, as in ev3link. Returns how much the motor jerks: the change of
 * its speed between two steps, compared with a finger that does not shake.
 */
static double joystick(const struct model *m, bool position, double shake, double interval, int *turns)
{
	struct motor s = {.m = m};
	int accel = m->type->max_speed * (position ? 10 : 20);
	struct tm_regulator r = {.run = m->type->run, .hold = m->type->hold, .max_speed = m->type->max_speed, .inertia_ms = m->type->inertia,
		.goal = position ? TM_GOAL_POSITION : TM_GOAL_SPEED, .accel = accel, .decel = accel};
	double duty = 0, last = 0, carry = 0, next = 0, before = 0, sum = 0, app = 0;
	s64 start;
	int n = 0;

	srand(1);
	*turns = 0;
	motor_run(&s, 0, 0.2);
	start = r.target = encoder(&s);
	if (position) r.speed = m->type->max_speed * 600;
	tm_regulator_start(&r, start, 0);
	for (double begin = s.t, t; (t = s.t - begin) < 5; n++) {
		double dt = 0.01 + 0.0015 * (rnd() - 0.5), power;
		double want = 0.3 + 0.2 * sin(t * 1.5) + shake * (rnd() - 0.5) * 2;

		if (t >= next) {
			next = t + interval * (0.5 + rnd());
			/* the app has a play of 1 degree for positions, like in Mixer.kt */
			if (!position) r.speed = (int)(m->type->max_speed * want) * 1000;
			else {
				double to = clamp(app, round(want * 90) - 1, round(want * 90) + 1);

				if (to != app) app = to, r.target = start + app * 1000, r.goal = TM_GOAL_POSITION;
			}
		}
		motor_run(&s, duty, dt);
		power = tm_regulator_update(&r, encoder(&s), speedometer(&s), (u32)(dt * 1e6)) / 100.0 + carry;
		if (position && tm_regulator_plan_done(&r) && abs(r.error) <= 1000) r.goal = TM_GOAL_HOLD;
		duty = trunc(power);
		carry = r.goal == TM_GOAL_HOLD ? 0 : power - duty;
		if (t > 1) sum += pow(s.speed - before, 2), *turns += duty * last < 0;
		last = duty;
		before = s.speed;
	}
	return sqrt(sum / n);
}

int main(int argc, char **argv)
{
	old_mode = argc > 1 && !strcmp(argv[1], "old");
	trace = argc > 1 && !strcmp(argv[1], "trace");
	if (trace) { test(&models[argc > 2 ? atoi(argv[2]) : 2], argc > 3 ? atof(argv[3]) : 360, argc > 4 ? atof(argv[4]) : 500, models[argc > 2 ? atoi(argv[2]) : 2].accel); return 0; }
	int bad = 0;
	printf("%-20s %9s %6s | %9s %7s %6s %9s %9s %8s\n", "motor", "distance", "speed", "overshoot", "error", "time", "max step", "peak acc", "hunting");
	for (size_t i = 0; i < sizeof models / sizeof *models; i++)
		for (int j = 0; j < 4; j++) {
			static const double d[] = {10, 90, 720, 720}, v[] = {100, 300, 500, 900};
			struct result x = test(&models[i], d[j], v[j], models[i].accel);
			bool ok = x.overshoot <= models[i].limit && fabs(x.error) <= 2 && x.hunting < 1 && x.time > 0;
			bad += !ok;
			printf("%-20s %9.0f %6.0f | %9.1f %7.1f %6.2f %8.0f%% %9.0f %8.1f %s\n", models[i].name, d[j], v[j],
			       x.overshoot, x.error, x.time, x.jerk, x.peak, x.hunting, ok ? "" : "BAD");
		}
	printf("%-24s %s\n", "power swing at a speed of", "    60    200    600");
	for (size_t i = 0; i < sizeof models / sizeof *models; i++) {
		static const double v[] = {60, 200, 600};
		bool ok = true;

		printf("%-24s", models[i].name);
		for (int j = 0; j < 3; j++) {
			double swing = shaking(&models[i], v[j]);

			ok &= swing <= 15;
			printf(" %5.0f%%", swing);
		}
		bad += !ok;
		printf(" %s\n", ok ? "" : "BAD");
	}
	printf("%-24s %s\n", "jerks with a joystick", "speed 10 ms  40 ms   position 10 ms  40 ms  (degrees per second, turns)");
	for (size_t i = 0; i < sizeof models / sizeof *models; i++) {
		bool ok = true;

		printf("%-24s", models[i].name);
		for (int j = 0; j < 4; j++) {
			int turns;
			double jerk = joystick(&models[i], j / 2, 0.01, j % 2 ? 0.04 : 0.01, &turns);

			ok &= jerk <= models[i].type->max_speed * (j / 2 ? 0.035 : 0.012) && (j / 2 || turns < 3);
			printf(" %7.1f %3d", jerk, turns);
		}
		bad += !ok;
		printf(" %s\n", ok ? "" : "BAD");
	}
	printf("RESULT %d failures\n", bad);
	return bad != 0;
}
