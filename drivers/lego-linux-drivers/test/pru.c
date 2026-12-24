// SPDX-License-Identifier: GPL-2.0-only
/*
 * Runs the real firmware of PRU1 on a computer, instruction by instruction, with a
 * model of the four motors and with the regulator of Linux.
 *
 * gcc -O2 -Iinclude -Iev3 test/pru.c -lm -o pru && ./pru <ev3-pru1.fw>
 */
#include <elf.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8; typedef uint16_t u16; typedef int32_t s32; typedef int64_t s64; typedef uint32_t u32; typedef uint64_t u64;
#define USEC_PER_SEC 1000000LL
#define EXPORT_SYMBOL_GPL(x)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define max_t(t, a, b) ((t)max((t)(a), (t)(b)))
#define min_t(t, a, b) ((t)min((t)(a), (t)(b)))
#define DIV_ROUND_CLOSEST(a, b) (((a) + (b) / 2) / (b))
#define clamp(v, lo, hi) (min(max((v), (lo)), (hi)))
#define clamp_t(t, v, lo, hi) ((t)min(max((t)(v), (t)(lo)), (t)(hi)))
#define abs(x) ((x) < 0 ? -(x) : (x))
static s64 div_s64(s64 a, s32 b) { return a / b; }
static u32 int_sqrt64(u64 x) { return (u32)sqrt((double)x); }
#include "../motors/tacho_motor_regulator.c"
#include "ev3_pru_motor_plan.h"

static int fails;

static void check(bool ok, const char *format, ...)
{
	va_list args;

	printf(ok ? "ok    " : "FAIL  ");
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	printf("\n");
	fails += !ok;
}

/* ---- the motors */

struct motor {
	double pos, speed;	/* counts of the PRU (half of a degree) */
	double max, tau, friction, load;
	int pins;		/* direction set by Linux: 1, -1, 0 = brake */
	long count;
};

#define CLOCK		150e6	/* of the PRU at the lowest frequency of the processor */
#define TIMER		24e6
#define SHARED		0x80000000u
#define DDR		0xc0000000u
#define PERIOD_EHRPWM	10000
#define PERIOD_ECAP	10001

static struct motor motors[4];
static u32 regs[32], pc, dram[128], dram_other[128], code[1024], timer_start;
static u8 shared[0x20000], ddr[0x10000];
static u32 gpio_out, statclr, events;
static u32 cmpa, cmpb, cap4[2], pwm_writes;
static u64 cycles, poll_last, poll_longest;
static u32 lowest_sp = 512;
static bool kicked, carry;

static double now(void) { return cycles / CLOCK; }
static u32 timer(void) { return timer_start + (u32)(u64)(cycles * (TIMER / CLOCK)); }

static double power(int i)
{
	double p = i == 0 ? cmpb : i == 1 ? cmpa : cap4[i - 2];

	return p / (i < 2 ? PERIOD_EHRPWM : PERIOD_ECAP);
}

/* the edges of a real encoder are not at even distances */
static const double edges[4] = {0, 1.3, 1.85, 3.3};

static void motors_run(void)
{
	const double h = 1e-5;

	for (int i = 0; i < 4; i++) {
		struct motor *m = &motors[i];
		double force = power(i) * 100 * m->pins - m->load, drive, v, part;
		int k = 0;

		if (fabs(m->speed) < 4 && fabs(force) <= m->friction) {
			m->speed = 0;
		} else {
			drive = force - copysign(m->friction, m->speed ? m->speed : force);
			v = m->speed + (drive / 100 * m->max - m->speed) / m->tau * h;
			m->speed = v * m->speed < 0 && fabs(force) <= m->friction ? 0 : v;
			m->pos += m->speed * h;
		}
		part = m->pos - floor(m->pos / 4) * 4;
		while (k < 3 && part >= edges[k + 1])
			k++;
		m->count = (long)floor(m->pos / 4) * 4 + k;
	}
}

/* two pins of the encoder: interrupt and direction */
static u32 pins(int i)
{
	static const u8 state[4] = {0, 2, 3, 1};

	return state[motors[i].count & 3];
}

static u32 gpio_in(int bank)
{
	switch (bank) {
	case 0: return (pins(0) & 1) << 4;
	case 1: return (pins(1) & 1) << 9 | (pins(2) & 1) << 30 | (pins(3) & 1) << 8;
	case 2: return pins(0) >> 1 << 27 | pins(1) >> 1 << 24 | pins(2) >> 1 << 29;
	default: return pins(3) >> 1 << 9 | gpio_out;
	}
}

/* ---- the PRU */

static void die(const char *what, u32 value)
{
	printf("FAIL  %s 0x%x at 0x%x\nRESULT 1 failures\n", what, value, pc * 4);
	exit(1);
}

static u8 *memory(u32 address, u32 len)
{
	if (address + len <= 0x200)
		return (u8 *)dram + address;
	if (address >= 0x2000 && address + len <= 0x2200)
		return (u8 *)dram_other + address - 0x2000;
	if (address >= SHARED && address + len <= SHARED + sizeof(shared))
		return shared + address - SHARED;
	if (address >= DDR && address + len <= DDR + sizeof(ddr))
		return ddr + address - DDR;
	return NULL;
}

static void load(u32 address, u8 *to, u32 len)
{
	const u8 *m = memory(address, len);
	u32 value;

	if (m) {
		cycles += address < 0x4000 ? 2 + len / 4 : 40 + len / 4;
		memcpy(to, m, len);
		return;
	}
	cycles += 60;	/* registers of the processor are far away */
	switch (address & ~3) {
	case 0x01c20014: value = timer(); break;
	case 0x01e26020: value = gpio_in(0); break;
	case 0x01e26048: value = gpio_in(1); break;
	case 0x01e26070: value = gpio_in(2); break;
	case 0x01e26098: value = gpio_in(3); break;
	case 0x01f02008: value = (PERIOD_EHRPWM - 1) << 16; break;
	case 0x01f06008: case 0x01f07008: value = PERIOD_ECAP; break;
	default: die("read of", address); return;
	}
	if ((address & 3) + len > 4)
		die("long read of", address);
	memcpy(to, (u8 *)&value + (address & 3), len);
}

static void store(u32 address, const u8 *from, u32 len)
{
	u8 *m = memory(address, len);
	u32 value = 0;

	cycles += address < 0x4000 ? 1 + len / 4 : 4 + len / 4;
	if (m) {
		memcpy(m, from, len);
		return;
	}
	memcpy(&value, from, min(len, 4u));
	switch (address) {
	case 0x4024: kicked = false; statclr++; return;
	case 0x01e26090: gpio_out |= value; return;
	case 0x01e26094: gpio_out &= ~value; return;
	case 0x01f02012: cmpa = value; break;
	case 0x01f02014: cmpb = value; break;
	case 0x01f06014: cap4[0] = value; break;
	case 0x01f07014: cap4[1] = value; break;
	default: die("write to", address);
	}
	/* a write of the neighbour as well would be a mistake */
	if (len != (address < 0x01f06000 ? 2 : 4))
		die("wrong length of a write to", address);
	pwm_writes++;
}

static u32 field(u32 f, u32 *shift)
{
	static const u32 mask[8] = {0xff, 0xff, 0xff, 0xff, 0xffff, 0xffff, 0xffff, 0xffffffff};

	*shift = f >> 5 < 4 ? (f >> 5) * 8 : f >> 5 < 7 ? ((f >> 5) - 4) * 8 : 0;
	return mask[f >> 5];
}

static u32 get(u32 f)
{
	u32 shift, mask = field(f, &shift), r = f & 31;
	u32 value = r == 31 ? (u32)kicked << 31 : regs[r];

	return value >> shift & mask;
}

static void set(u32 f, u32 value)
{
	u32 shift, mask = field(f, &shift), r = f & 31;

	if (r == 31) {
		if (value & 32)
			events |= 1u << (value & 31);
		return;
	}
	regs[r] = (regs[r] & ~(mask << shift)) | (value & mask) << shift;
	if (r == 2 && (f >> 5) == 7 && regs[2] < lowest_sp)
		lowest_sp = regs[2];
}

static void step(void)
{
	u32 op, a, b, len, address, next = pc + 1;
	u64 sum;

	if (pc >= 1024)
		die("program counter", pc);
	op = code[pc];
	cycles++;
	b = op & 1u << 24 ? op >> 16 & 255 : 0;

	switch (op >> 29) {
	case 0:
		a = get(op >> 8 & 255);
		if (!(op & 1u << 24))
			b = get(op >> 16 & 255);
		switch (op >> 25 & 15) {
		case 0: sum = (u64)a + b; carry = sum >> 32; a = sum; break;
		case 1: sum = (u64)a + b + carry; carry = sum >> 32; a = sum; break;
		case 2: carry = a >= b; a -= b; break;
		case 3: sum = (u64)a - b - !carry; carry = !(sum >> 32); a = sum; break;
		case 4: a <<= b & 31; break;
		case 5: a >>= b & 31; break;
		case 6: carry = b >= a; a = b - a; break;
		case 7: sum = (u64)b - a - !carry; carry = !(sum >> 32); a = sum; break;
		case 8: a &= b; break;
		case 9: a |= b; break;
		case 10: a ^= b; break;
		case 11: a = ~a; break;
		case 12: a = min(a, b); break;
		case 13: a = max(a, b); break;
		case 14: a &= ~(1u << (b & 31)); break;
		case 15: a |= 1u << (b & 31); break;
		}
		set(op & 255, a);
		break;
	case 1:
		switch (op >> 25 & 15) {
		case 0: case 1:
			a = op & 1u << 24 ? op >> 8 & 0xffff : get(op >> 16 & 255);
			if (op >> 25 & 1)
				set(op & 255, next);
			next = a;
			break;
		case 2: set(op & 255, op >> 8 & 0xffff); break;
		default: die("instruction", op);
		}
		break;
	case 2: case 3:
		a = get(op >> 8 & 255);
		if (!(op & 1u << 24))
			b = get(op >> 16 & 255);
		if ((op & 1u << 29 && b > a) || (op & 1u << 28 && b == a) || (op & 1u << 27 && b < a))
			goto branch;
		break;
	case 6:
		a = get(op >> 8 & 255);
		if (!(op & 1u << 24))
			b = get(op >> 16 & 255);
		if (a >> (b & 31) & 1 ? op & 1u << 28 : op & 1u << 27)
			goto branch;
		break;
	case 4: case 7:
		if (op >> 29 == 4) {
			a = op >> 8 & 31;
			if (a > 1)
				die("constant", a);
			address = a ? 0x01c20000 : 0x4000;
		} else {
			address = regs[op >> 8 & 31];
		}
		address += op & 1u << 24 ? b : get(op >> 16 & 255);
		len = (op >> 25 & 7) << 4 | (op >> 13 & 7) << 1 | (op >> 7 & 1);
		/* the length can also be in a byte of R0 */
		len = len > 123 ? regs[0] >> (len - 124) * 8 & 255 : len + 1;
		if (!len)
			die("no length", op);
		a = (op & 31) * 4 + (op >> 5 & 3);
		if (a + len > 120)
			die("registers of", op);
		if (op & 1u << 28)
			load(address, (u8 *)regs + a, len);
		else
			store(address, (u8 *)regs + a, len);
		break;
	default:
		die("instruction", op);
	}
	pc = next;
	return;
branch:
	pc += (s32)(((op >> 25 & 3) << 8 | (op & 255)) << 22) >> 22;
}

static double moved;

/* Runs the PRU and the motors for some time in seconds. */
static void run(double time)
{
	double end = now() + time;

	while (now() < end) {
		u32 op = code[pc & 1023];

		step();
		/* LBCO from the timer: a new turn of the main loop */
		if (op >> 29 == 4 && op & 1u << 28) {
			poll_longest = max(poll_longest, cycles - poll_last);
			poll_last = cycles;
		}
		if (now() - moved >= 1e-5) {
			motors_run();
			moved += 1e-5;
		}
	}
}

static void start(const char *name)
{
	static u8 file[1 << 20];
	const Elf32_Ehdr *e = (void *)file;
	const Elf32_Phdr *p;
	FILE *f = fopen(name, "rb");

	if (!f || fread(file, 1, sizeof(file), f) < sizeof(*e)) {
		perror(name);
		exit(2);
	}
	fclose(f);
	memset(dram, 0xa5, sizeof(dram));
	memset(shared, 0x5b, sizeof(shared));	/* what was there before */
	p = (void *)(file + e->e_phoff);
	for (int i = 0; i < e->e_phnum; i++, p++)
		if (p->p_type == PT_LOAD)
			memcpy((p->p_flags & PF_X ? (u8 *)code : (u8 *)dram) + p->p_paddr, file + p->p_offset, p->p_filesz);
	pc = e->e_entry / 4;
}

/* ---- Linux */

struct vring { u32 desc, avail, used; };
static struct vring rings[2];

static u32 *ddr32(u32 address) { return (u32 *)(ddr + address - DDR); }
static u16 *ddr16(u32 address) { return (u16 *)(ddr + address - DDR); }

/* ring 0 brings messages to Linux, ring 1 to the PRU */
static void linux_starts(void)
{
	u8 *table = (u8 *)dram + 0x100, *vdev = table + ((u32 *)table)[4];

	for (int i = 0; i < 2; i++) {
		u32 base = DDR + i * 0x1000;

		*(u32 *)(vdev + 28 + 20 * i) = base;
		rings[i] = (struct vring){base, base + 256, base + 256 + 4 + 32 + 2};
		rings[i].used = (rings[i].used + 15) & ~15u;
		for (int j = 0; j < 16; j++) {
			ddr32(base)[j * 4] = DDR + 0x4000 + (i * 16 + j) * 512;
			ddr32(base)[j * 4 + 2] = 512;
			ddr16(rings[i].avail)[2 + j] = j;
		}
	}
	ddr16(rings[0].avail)[1] = 16;
	vdev[25 - 1] = 4;	/* DRIVER_OK */
}

#define MOTORS		((volatile struct ev3_pru_motors *)(shared + 0x2000 + 0x2400))
#define POSITION(i, n)	(((u32 *)(shared + 0x2000))[(i) * 256 + (n)])
#define TIME(i, n)	(((u32 *)(shared + 0x3000))[(i) * 256 + (n)])
#define HEAD(i)		(((u32 *)(shared + 0x4000))[i])
#define LED(i)		(shared[0x4010 + (i)])

static u32 seq[4];

static void command(int i, struct ev3_pru_motor_cmd c)
{
	volatile struct ev3_pru_motor_cmd *to = &MOTORS->cmd[i];

	to->seq = ++seq[i];
	run(1e-6);		/* the PRU can look at any moment */
	to->ref = c.ref;
	to->step = c.step;
	run(1e-6);
	to->base = c.base;
	to->kp = c.kp;
	to->kd = c.kd;
	to->max_error = c.max_error;
	to->direction = c.direction;
	run(1e-6);
	to->seq = ++seq[i];
	motors[i].pins = c.direction;
}

static double rnd(void) { return rand() / (double)RAND_MAX; }

/* the same as in ev3_pru.c */
static s32 speedometer(int i)
{
	u32 head = HEAD(i), tail, x = 0;

	do {
		x += 4;
		tail = (head - x) & 255;
		if (POSITION(i, head) == POSITION(i, tail))
			return 0;
	} while (TIME(i, head) - TIME(i, tail) < 480000 && x < 64);
	return (s64)(s32)(POSITION(i, head) - POSITION(i, tail)) * 24000000 / (TIME(i, head) - TIME(i, tail)) * 500;
}

struct type { struct tm_gains run, hold; int max_speed, inertia; double speed, tau, friction; };
static const struct type large = {{60000, 10000, 3500}, {45000, 100000, 3000}, 1050, 130, 2000, 0.08, 5};
static const struct type medium = {{25000, 30000, 900}, {25000, 60000, 800}, 1560, 60, 2900, 0.035, 6};

/* the PRU gets only the power, as if Linux wrote it to the PWM */
static bool only_linux;

struct result { double overshoot, error, ripple, drop, lag, low, high; bool done; };

/*
 * All four motors at once: a movement, then a constant speed with a sudden load.
 * @stall: how long Linux sometimes has no time
 */
static void drive(double distance, double speed, double load, double stall, struct result *x)
{
	struct tm_regulator r[4];
	double first = now(), begin[4], sum[4] = {0}, last = 0.01;
	int n = 0;

	for (int i = 0; i < 4; i++) {
		const struct type *t = i & 1 ? &medium : &large;
		int accel = t->max_speed * 2, sign = i & 2 ? -1 : 1;

		motors[i].max = t->speed;
		motors[i].tau = t->tau;
		motors[i].friction = t->friction;
		motors[i].load = 0;
		r[i] = (struct tm_regulator){.run = t->run, .hold = t->hold, .max_speed = t->max_speed, .inertia_ms = t->inertia,
			.goal = distance ? TM_GOAL_POSITION : TM_GOAL_SPEED, .speed = speed * 1000 * (distance ? 1 : sign), .accel = accel, .decel = accel};
		begin[i] = motors[i].count;
		tm_regulator_start(&r[i], (s32)POSITION(i, HEAD(i)) * 500LL, 0);
		r[i].target = r[i].ref_pos + (s64)(distance * 1000) * sign;
		x[i] = (struct result){.low = 100};
	}
	while (now() - first < (distance ? distance / speed + 1 : 2.5)) {
		double dt = 0.01 + 0.0015 * (rnd() - 0.5), t = now() - first;

		if (stall && rnd() < 0.03)
			dt += stall;
		for (int i = 0; i < 4; i++) {
			struct ev3_pru_motor_cmd c = {0};
			s64 p = (s32)POSITION(i, HEAD(i)) * 500LL;
			int power = tm_regulator_update(&r[i], p, speedometer(i), clamp(last * 1e6, 1000, 50000));

			if (distance && tm_regulator_plan_done(&r[i]) && abs(r[i].error) <= 1500) {
				r[i].goal = TM_GOAL_HOLD;
				x[i].done = true;
			}
			ev3_pru_motor_plan(&c, &r[i], power >= 0);
			if (only_linux) {
				c.kp = c.kd = 0;
				c.base = power * EV3_PRU_MOTOR_FULL / 10000;
			}
			command(i, c);
			if (!distance && t > 1.6)
				motors[i].load = load * (i & 2 ? -1 : 1);
		}
		last = dt;
		for (double part = 0; part < dt; part += 0.002) {
			run(min(0.002, dt - part));
			for (int i = 0; i < 4; i++) {
				double real = (i & 2 ? -1 : 1) * motors[i].speed / 2;

				if (!distance && t > 1 && t <= 1.6)
					sum[i] += pow(real - speed, 2), n++,
					x[i].low = min(x[i].low, power(i) * 100), x[i].high = max(x[i].high, power(i) * 100);
				if (!distance && t > 1.6)
					x[i].drop = max(x[i].drop, fabs(real - speed));
				x[i].overshoot = max(x[i].overshoot, (i & 2 ? -1 : 1) * (motors[i].pos - begin[i]) / 2 - distance);
				x[i].lag = max(x[i].lag, fabs(motors[i].count - (double)(s32)POSITION(i, HEAD(i))));
			}
		}
	}
	for (int i = 0; i < 4; i++) {
		x[i].error = (i & 2 ? -1 : 1) * (motors[i].pos - begin[i]) / 2 - distance;
		x[i].ripple = sqrt(sum[i] / max(n / 4, 1));
	}
}

static void release(int i) { command(i, (struct ev3_pru_motor_cmd){0}); }

int main(int argc, char **argv)
{
	static const double powers[] = {0, 0.0001, 0.01, 0.337, 0.5, 0.99999, 1};
	struct result x[4];
	bool ok;
	u32 writes, late;

	if (argc != 2)
		return 2;
	for (int i = 0; i < 4; i++)
		motors[i] = (struct motor){.max = 2000, .tau = 0.08, .friction = 5};
	timer_start = 0u - (u32)(TIMER * 1.5);	/* the timer passes zero in the test */

	start(argv[1]);
	run(0.001);
	linux_starts();
	run(0.001);

	/* messages */
	ok = ddr16(rings[0].used)[1] == 1 && !strcmp((char *)ddr + 0x4000 + 16, "ev3-tacho-rpmsg");
	check(ok, "the firmware starts and introduces itself");
	u32 *message = ddr32(DDR + 0x4000 + 16 * 512);
	message[0] = 1024; message[1] = 30; message[2] = 0; message[3] = 8 | 0 << 16; message[4] = 0; message[5] = 0;
	ddr32(rings[1].desc)[2] = 24;
	ddr16(rings[1].avail)[1] = 1;
	kicked = true;
	run(0.001);
	u32 *answer = ddr32(DDR + 0x4000 + 512);
	check(ddr16(rings[0].used)[1] == 2 && answer[5] == SHARED + 0x2000, "it says where the data are");
	memset(shared + 0x2000, 0, 8192 + 20);	/* like the driver */
	check(MOTORS->magic == EV3_PRU_MOTOR_MAGIC && !MOTORS->late, "it can regulate motors");
	poll_longest = 0;
	check(!pwm_writes, "the outputs belong to Linux until it asks");

	/* power */
	ok = true;
	for (size_t j = 0; j < sizeof(powers) / sizeof(*powers); j++)
		for (int sign = -1; sign <= 1; sign += 2)
			for (int i = 0; i < 4; i++) {
				int base = powers[j] * EV3_PRU_MOTOR_FULL * sign;

				motors[i].load = 0;
				command(i, (struct ev3_pru_motor_cmd){.base = base, .direction = sign});
				run(50e-6);
				ok &= fabs(power(i) - powers[j]) < 0.0003 && MOTORS->state[i].ack == seq[i] && MOTORS->state[i].power == base;
				ok &= powers[j] < 1 || power(i) == 1;
				if (!ok)
					die("bad power of motor", i);
			}
	check(ok, "power from 0 to 100 %% on all four outputs, less than 60 us after the command");
	command(0, (struct ev3_pru_motor_cmd){.base = -30000, .direction = 1});
	run(0.0005);
	check(power(0) == 0 && MOTORS->state[0].power == 0, "it never turns against the pins");
	command(0, (struct ev3_pru_motor_cmd){.base = 90000, .direction = 1});
	run(0.0005);
	check(power(0) == 1, "not more than 100 %%");

	/* a command that is being written */
	MOTORS->cmd[0].seq = seq[0] + 1;
	MOTORS->cmd[0].base = 100;
	run(0.005);
	check(power(0) == 1, "an unfinished command is not used");
	MOTORS->cmd[0].base = 0;
	seq[0] += 2;
	MOTORS->cmd[0].seq = seq[0];
	run(0.0005);
	check(power(0) == 0, "when it is finished, it is");

	/* Linux is dead */
	for (int i = 0; i < 4; i++)
		command(i, (struct ev3_pru_motor_cmd){.base = 40000, .direction = 1});
	late = MOTORS->late;
	run(0.09);
	ok = true;
	for (int i = 0; i < 4; i++)
		ok &= power(i) > 0.6;
	check(ok, "motors run on when Linux has no time for 90 ms");
	run(0.02);
	ok = MOTORS->late == late + 4;
	for (int i = 0; i < 4; i++)
		ok &= power(i) == 0;
	check(ok, "they stop when it is dead (%u)", MOTORS->late - late);
	run(0.3);
	check(MOTORS->late == late + 4 && !power(2), "and stay so");
	command(2, (struct ev3_pru_motor_cmd){.base = 20000, .direction = 1});
	run(0.001);
	check(power(2) > 0.3, "the next command works again");

	/* back to Linux */
	for (int i = 0; i < 4; i++)
		release(i);
	run(0.002);
	ok = !power(0) && !power(1) && !power(2) && !power(3) && MOTORS->state[3].ack == seq[3];
	writes = pwm_writes;
	cmpa = cmpb = 1234;
	run(0.2);
	check(ok && pwm_writes == writes, "a released motor has no power and the output is not touched any more");
	cmpa = cmpb = 0;

	/* lights */
	LED(0) = 64; LED(3) = 255;
	u32 on[2] = {0}, all = 0;
	for (double end = now() + 0.03; now() < end; all++) {
		run(3e-6);
		on[0] += gpio_out >> 13 & 1;
		on[1] += gpio_out >> 12 & 1;
	}
	check(fabs(on[0] / (double)all - 0.25) < 0.04 && on[1] / (double)all > 0.95, "lights: %.2f %.2f", on[0] / (double)all, on[1] / (double)all);

	/* the encoders at twice the highest speed of a motor */
	run(0.3);
	long lost = 0;
	for (int i = 0; i < 4; i++) {
		motors[i] = (struct motor){.pos = motors[i].pos, .max = 6500, .tau = 0.02, .friction = 0, .count = motors[i].count};
		lost -= motors[i].count - (s32)POSITION(i, HEAD(i));
	}
	for (int j = 0; j < 100; j++) {
		for (int i = 0; i < 4; i++)
			command(i, (struct ev3_pru_motor_cmd){.base = 65536, .ref = 5, .step = 70000, .kp = 65535, .kd = 65535, .max_error = 1, .direction = j / 25 & 1 ? 1 : -1});
		run(0.01);
	}
	for (int i = 0; i < 4; i++)
		release(i);
	run(0.3);
	ok = true;
	for (int i = 0; i < 4; i++) {
		lost += motors[i].count - (s32)POSITION(i, HEAD(i));
		ok &= motors[i].count - (s32)POSITION(i, HEAD(i)) == 0;
	}
	check(ok, "no step of an encoder is lost at 6500 counts per second (%ld)", lost);

	/* movements */
	for (int j = 0; j < 4; j++) {
		static const double distance[] = {720, 90, 10, 720}, speed[] = {900, 300, 100, 500};
		double limit = j == 3 ? 6 : 4;

		drive(distance[j], speed[j], 0, j == 3 ? 0.03 : 0, x);
		ok = true;
		for (int i = 0; i < 4; i++)
			ok &= x[i].overshoot < limit && fabs(x[i].error) <= 2 && x[i].done && x[i].lag <= 1;
		check(ok, "%4.0f degrees%s: overshoot %.1f %.1f %.1f %.1f, error %.1f %.1f %.1f %.1f", distance[j], j == 3 ? ", Linux is late" : "",
		      x[0].overshoot, x[1].overshoot, x[2].overshoot, x[3].overshoot, x[0].error, x[1].error, x[2].error, x[3].error);
	}
	/* long way, the reference turns over at 32768 counts */
	drive(16000, 990, 0, 0, x);
	ok = true;
	for (int i = 0; i < 4; i++)
		ok &= i & 1 ? fabs(x[i].error) <= 2 : true;
	check(ok, "44 turns, the reference goes over its range: error %.1f %.1f", x[1].error, x[3].error);

	for (int j = 0; j < 2; j++) {
		drive(0, 400, 20, j ? 0.03 : 0, x);
		ok = true;
		for (int i = 0; i < 4; i++)
			ok &= x[i].ripple < 25 && x[i].drop < (j ? 330 : 170);
		check(ok, "speed 400 with a load of 20 %%%s: ripple %.0f %.0f %.0f %.0f, drop %.0f %.0f %.0f %.0f", j ? ", Linux is late" : "",
		      x[0].ripple, x[1].ripple, x[2].ripple, x[3].ripple, x[0].drop, x[1].drop, x[2].drop, x[3].drop);
	}
	/*
	 * Is it worth it? The same with constant power between the steps of Linux. One
	 * measurement says little, the times of the steps are random, so all are added.
	 * The power of a light motor has to be steady too, otherwise it twitches and is loud.
	 */
	double with[2] = {0}, without[2] = {0};

	for (int j = 0; j < 5; j++) {
		static const int speeds[5] = {50, 200, 400, 600, 800};
		struct result alone[4];

		drive(0, speeds[j], 0, 0, x);
		only_linux = true;
		drive(0, speeds[j], 0, 0, alone);
		only_linux = false;
		ok = true;
		for (int i = 0; i < 4; i++) {
			with[i & 1] += x[i].ripple / 10;
			without[i & 1] += alone[i].ripple / 10;
			ok &= x[i].ripple < 10 && (!(i & 1) || x[i].high - x[i].low <= 10);
		}
		check(ok, "speed %d: ripple %.1f %.1f, Linux alone %.1f %.1f, power of the medium motor %.0f to %.0f %%",
		      speeds[j], x[0].ripple, x[1].ripple, alone[0].ripple, alone[1].ripple, x[1].low, x[1].high);
	}
	check(with[0] < without[0] && with[1] < without[1], "average ripple %.1f %.1f, Linux alone %.1f %.1f",
	      with[0], with[1], without[0], without[1]);
	check(MOTORS->late == late + 4, "no motor was stopped by mistake");
	check(poll_longest / CLOCK < 60e-6, "the main loop takes at most %.1f us", poll_longest / CLOCK * 1e6);
	check(lowest_sp >= 40, "%u of 256 B of the stack are left", lowest_sp);
	printf("RESULT %d failures\n", fails);
	return fails != 0;
}
