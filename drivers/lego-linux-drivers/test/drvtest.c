// SPDX-License-Identifier: GPL-2.0-only
/* Exercises the EV3 drivers against the simulated peripherals (ev3_mock.c). */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define N_LEGOEV3 29
#define MOCK "/sys/devices/platform/mock-ev3/"

static int failures;

static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void msleep(int ms) { usleep(ms * 1000); }

static void check(int ok, const char *fmt, ...)
{
	va_list ap;

	printf("%s ", ok ? "PASS" : "FAIL");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
	fflush(stdout);
	failures += !ok;
}

static int rd(const char *path, char *buf, size_t n)
{
	int fd = open(path, O_RDONLY), r;

	buf[0] = 0;
	if (fd < 0)
		return -errno;
	r = read(fd, buf, n - 1);
	if (r < 0)
		r = -errno;
	close(fd);
	if (r >= 0)
		buf[r] = 0;
	if (r > 0 && buf[r - 1] == '\n')
		buf[r - 1] = 0;
	return r;
}

static int wr(const char *path, const char *fmt, ...)
{
	char buf[128];
	va_list ap;
	int fd, r, n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	fd = open(path, O_WRONLY);
	if (fd < 0)
		return -errno;
	r = write(fd, buf, n);
	if (r < 0)
		r = -errno;
	close(fd);
	return r;
}

static char dev[400];

static const char *at(const char *name)
{
	static char p[4][400];
	static int i;

	i = (i + 1) & 3;
	snprintf(p[i], sizeof(p[i]), "%s/%s", dev, name);
	return p[i];
}

static const char *get(const char *name)
{
	static char v[4][4096];
	static int i;
	int r;

	i = (i + 1) & 3;
	r = rd(at(name), v[i], sizeof(v[i]));
	if (r < 0)
		snprintf(v[i], sizeof(v[i]), "E%d", -r);
	return v[i];
}

static int find(const char *class)
{
	char path[128];
	struct dirent *e;
	DIR *d;

	snprintf(path, sizeof(path), "/sys/class/%s", class);
	d = opendir(path);
	if (!d)
		return 0;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(dev, sizeof(dev), "%s/%s", path, e->d_name);
		closedir(d);
		return 1;
	}
	closedir(d);
	return 0;
}

static int wait_dev(const char *class, int present, int ms)
{
	long t = now_ms();

	while (now_ms() - t < ms) {
		/* the attributes show up slightly after the class link */
		if (find(class) == present && (!present || access(at("uevent"), F_OK) == 0)) {
			if (present)
				msleep(20);
			return now_ms() - t;
		}
		msleep(5);
	}
	return -1;
}

static void mv(int ch, int v) { wr(MOCK "adc_mv", "%d %d", ch, v); }

/* returns ms until the attribute satisfies want/absent, using POLLPRI only */
static int poll_attr(const char *attr, const char *want, int present, int ms)
{
	long t = now_ms();
	char buf[128];
	int fd = open(at(attr), O_RDONLY), r;
	struct pollfd p = { .fd = fd, .events = POLLPRI };

	for (;;) {
		lseek(fd, 0, SEEK_SET);
		r = read(fd, buf, sizeof(buf) - 1);
		if (r < 0)
			break;
		buf[r] = 0;
		if (!!strstr(buf, want) == present) {
			close(fd);
			return now_ms() - t;
		}
		r = ms - (now_ms() - t);
		if (r <= 0 || poll(&p, 1, r) <= 0)
			break;
	}
	close(fd);
	return -1;
}

static long align_faults(void)
{
	char b[512], *p;

	rd("/proc/cpu/alignment", b, sizeof(b));
	p = strstr(b, "System:");
	return p ? strtol(p + 7, NULL, 10) : -1;
}

static void cpustat(long *intr, long *ctxt)
{
	char b[8192], *p;

	rd("/proc/stat", b, sizeof(b));
	p = strstr(b, "intr ");
	*intr = p ? atol(p + 5) : 0;
	p = strstr(b, "ctxt ");
	*ctxt = p ? atol(p + 5) : 0;
}

static void touch_plug(int in)
{
	mv(1, 0);
	mv(0, in ? 417 : 5000);
}

static void motor_plug(int in) { mv(2, in ? 500 : 2500); }

static void test_touch(void)
{
	char all[64], part[64];
	long a;
	int t, fd, n, i;

	touch_plug(1);
	t = wait_dev("lego-sensor", 1, 3000);
	check(t >= 0, "touch sensor detected after %d ms", t);
	if (t < 0)
		return;
	check(!strcmp(get("driver_name"), "lego-ev3-touch"), "driver_name=%s", get("driver_name"));
	check(!strcmp(get("address"), "ev3-ports:in1"), "address=%s", get("address"));
	check(!strcmp(get("value0"), "0"), "value0=%s when released", get("value0"));
	check(!strcmp(get("value1"), "E6"), "value1=%s (no such value)", get("value1"));
	mv(1, 4000);
	t = poll_attr("value0", "1", 1, 1000);
	check(t >= 0 && t < 60, "press reported by poll() after %d ms", t);

	fd = open(at("bin_data"), O_RDONLY);
	n = pread(fd, all, 32, 0);
	for (i = 0; i < n; i++)
		if (pread(fd, part + i, 1, i) != 1)
			break;
	check(n > 0 && i == n && !memcmp(all, part, n),
	      "bin_data read byte by byte matches (%d/%d bytes)", i, n);
	close(fd);

	a = align_faults();
	msleep(2000);
	check(align_faults() == a, "unaligned kernel accesses in 2 s: %ld", align_faults() - a);

	touch_plug(0);
	t = wait_dev("lego-sensor", 0, 3000);
	check(t >= 0, "sensor removal detected after %d ms", t);
}

static int num(const char *attr) { return atoi(get(attr)); }

static int cmd(const char *c) { return wr(at("command"), "%s", c); }

static void test_motor(void)
{
	int t, p0, p1;

	motor_plug(1);
	t = wait_dev("tacho-motor", 1, 3000);
	check(t >= 0, "motor detected after %d ms", t);
	if (t < 0)
		return;
	check(!strcmp(get("driver_name"), "lego-ev3-l-motor"), "driver_name=%s", get("driver_name"));
	printf("INFO commands=%s\nINFO stop_actions=%s count_per_rot=%s\n", get("commands"), get("stop_actions"), get("count_per_rot"));
	msleep(100);

	wr(at("speed_sp"), "500");
	wr(at("stop_action"), "hold");
	wr(at("position_sp"), "360");
	p0 = num("position");
	check(cmd("run-to-rel-pos") > 0, "run-to-rel-pos accepted");
	check(poll_attr("state", "running", 1, 500) >= 0, "state becomes running: '%s'", get("state"));
	t = poll_attr("state", "running", 0, 5000);
	check(t > 500 && t < 1600, "360 degrees at 500 deg/s finished after %d ms", t);
	msleep(300);
	p1 = num("position");
	check(abs(p1 - p0 - 360) <= 5, "position moved by %d (wanted 360), state '%s'", p1 - p0, get("state"));

	wr(at("stop_action"), "coast");
	wr(at("time_sp"), "500");
	cmd("run-timed");
	msleep(60);
	t = poll_attr("state", "running", 0, 3000) + 60;
	check(t >= 480 && t <= 600, "run-timed 500 ms ended after %d ms", t);

	/* a new movement continues from the speed of a coasting motor */
	msleep(1000);
	wr(at("ramp_up_sp"), "600");
	wr(at("ramp_down_sp"), "600");
	wr(at("speed_sp"), "900");
	cmd("run-forever");
	msleep(200);
	p0 = num("speed");
	check(strstr(get("state"), "ramping") != NULL, "ramping: state '%s' speed %d", get("state"), p0);
	msleep(900);
	p1 = num("speed");
	check(p1 > 850 && p1 < 950 && p0 < p1 - 200, "ramped to speed %d (wanted 900)", p1);
	cmd("stop");
	t = poll_attr("state", "r", 0, 3000);
	check(t > 300, "ramped down in %d ms, state '%s'", t, get("state"));
	wr(at("ramp_up_sp"), "0");
	wr(at("ramp_down_sp"), "0");

	wr(at("polarity"), "inversed");
	msleep(500);
	p0 = num("position");
	wr(at("duty_cycle_sp"), "50");
	cmd("run-direct");
	msleep(500);
	p1 = num("position");
	check(p1 > p0 + 50, "inverted run-direct goes up as well: %d -> %d, duty %s", p0, p1, get("duty_cycle"));
	wr(at("polarity"), "normal");
	cmd("stop");

	wr(at("speed_sp"), "300");
	cmd("run-forever");
	msleep(200);
	wr(MOCK "blocked", "1");
	t = poll_attr("state", "stalled", 1, 3000);
	check(t >= 0, "stall reported after %d ms: '%s'", t, get("state"));
	wr(MOCK "blocked", "0");
	cmd("reset");
	msleep(400);
	check(!strcmp(get("speed_sp"), "0") && !strcmp(get("state"), ""), "reset: state '%s'", get("state"));
	check(cmd("bogus") == -EINVAL, "unknown command rejected");
	check(wr(at("speed_sp"), "99999") == -EINVAL, "excessive speed rejected");
}

#define PRU_ENABLED	"/sys/module/ev3_pru_motors/parameters/enabled"

static void pru(int *commands, int *late, int *power)
{
	char b[64];

	*commands = *late = *power = -2;
	rd(MOCK "pru", b, sizeof(b));
	sscanf(b, "%d %d %d", commands, late, power);
}

/* one turn at 500 degrees per second, returns the error */
static int turn(void)
{
	int p0 = num("position"), t;

	wr(at("stop_action"), "hold");
	wr(at("speed_sp"), "500");
	wr(at("position_sp"), "360");
	cmd("run-to-rel-pos");
	msleep(50);
	t = poll_attr("state", "running", 0, 3000);
	msleep(200);

	return t < 0 ? 999 : num("position") - p0 - 360;
}

/* the emulator stops for a moment now and then, so the speed of one moment says little */
static int average_speed(void)
{
	int p, n0, l0, n, l, v;
	char b[64];
	long t;

	rd(MOCK "pru", b, sizeof(b));
	sscanf(b, "%*d %*d %*d %d %d", &n0, &l0);
	/* reading takes long as well, the time is from the middle of it */
	t = now_ms();
	p = num("position");
	t += now_ms();
	msleep(1000);
	t -= now_ms();
	p = num("position") - p;
	t = -(t - now_ms()) / 2;
	rd(MOCK "pru", b, sizeof(b));
	sscanf(b, "%*d %*d %*d %d %d", &n, &l);
	v = p * 1000 / t;
	printf("INFO speed %d in %ld ms, %d samples, %d ms lost\n", v, t, n - n0, l - l0);
	return v;
}

/* the same with the PRU, without it, and when it dies in the middle */
static void test_pru(void)
{
	int c0, c1, late, late1, power, e, p0, p1;

	motor_plug(1);
	if (wait_dev("tacho-motor", 1, 3000) < 0) {
		check(0, "motor for the PRU");
		return;
	}
	cmd("reset");
	msleep(300);
	pru(&c0, &late, &power);
	check(power == -1, "a resting motor belongs to Linux (%d)", power);
	e = turn();
	pru(&c1, &late1, &power);
	check(abs(e) <= 2 && c1 - c0 > 50, "PRU: a turn with error %d and %d commands", e, c1 - c0);
	check(power >= 0, "PRU: it holds the motor");
	wr(at("stop_action"), "coast");
	cmd("stop");
	msleep(50);
	pru(&c1, &late1, &power);
	check(power == -1, "PRU: a stopped motor is released (%d)", power);

	/* constant power needs news as well, the PRU would stop it after 100 ms */
	wr(at("duty_cycle_sp"), "40");
	cmd("run-direct");
	msleep(600);
	pru(&c1, &late1, &power);
	check(late1 == late && abs(power - 65536 * 40 / 100) < 700 && !strcmp(get("duty_cycle"), "40"),
	      "PRU: run-direct has power %d of 65536, duty %s, late %d", power, get("duty_cycle"), late1 - late);
	cmd("stop");
	msleep(300);

	/* dies while the motor runs */
	wr(at("speed_sp"), "400");
	cmd("run-forever");
	msleep(500);
	wr(MOCK "pru", "0");
	msleep(500);
	p0 = num("speed");
	e = num("duty_cycle");
	check(e > 0, "dead PRU: Linux drives the motor, speed %d duty %d", p0, e);
	cmd("stop");
	wr(MOCK "pru", "1");
	msleep(400);
	pru(&c0, &late, &power);
	e = turn();
	pru(&c1, &late1, &power);
	check(abs(e) <= 3 && c1 - c0 <= 1, "after that Linux alone: error %d, %d commands", e, c1 - c0);

	/* the user gives it another chance */
	wr(at("stop_action"), "coast");
	cmd("stop");
	wr(PRU_ENABLED, "0");
	msleep(50);
	e = turn();
	check(abs(e) <= 3, "PRU turned off: error %d", e);
	wr(PRU_ENABLED, "1");
	pru(&c0, &late, &power);
	e = turn();
	pru(&c1, &late1, &power);
	check(abs(e) <= 2 && c1 - c0 > 50, "PRU turned on again while the motor holds: error %d, %d commands", e, c1 - c0);
	/* and off in the middle of a movement */
	cmd("run-forever");
	msleep(300);
	p0 = average_speed();
	wr(PRU_ENABLED, "0");
	p1 = average_speed();
	wr(PRU_ENABLED, "1");
	e = average_speed();
	check(abs(p0 - 500) < 15 && abs(p1 - 500) < 15 && abs(e - 500) < 15,
	      "switched while it runs: speed %d %d %d", p0, p1, e);
	cmd("reset");
}

static volatile int stop_threads;

static void *hammer(void *arg)
{
	static const char *const c[] = { "run-forever", "run-timed", "stop",
		"run-to-rel-pos", "run-direct", "run-to-abs-pos", "reset" };
	unsigned int seed = (long)arg;

	while (!stop_threads) {
		wr(at("speed_sp"), "%d", rand_r(&seed) % 800);
		wr(at("position_sp"), "%d", rand_r(&seed) % 60);
		wr(at("time_sp"), "%d", rand_r(&seed) % 20);
		wr(at("ramp_up_sp"), "%d", rand_r(&seed) % 3 * 50);
		wr(at("command"), "%s", c[rand_r(&seed) % 7]);
		get("state");
	}
	return NULL;
}

static void test_motor_stress(void)
{
	pthread_t t[4];
	int i, p, r, bad = 0;

	if (!find("tacho-motor"))
		return;
	stop_threads = 0;
	for (i = 0; i < 4; i++)
		pthread_create(&t[i], NULL, hammer, (void *)(long)(i + 1));
	sleep(5);
	stop_threads = 1;
	for (i = 0; i < 4; i++)
		pthread_join(t[i], NULL);
	wr(at("ramp_up_sp"), "0");
	wr(at("ramp_down_sp"), "0");
	cmd("stop");
	p = poll_attr("state", "r", 0, 3000);
	check(p >= 0, "motor stops after 4 threads fought over it (state '%s')", get("state"));

	/* a new command right after the target was reached must survive */
	wr(at("stop_action"), "coast");
	wr(at("speed_sp"), "600");
	for (i = 0; i < 30; i++) {
		wr(at("position_sp"), "30");
		cmd("run-to-rel-pos");
		poll_attr("state", "running", 0, 2000);
		wr(at("time_sp"), "100");
		cmd("run-timed");
		r = poll_attr("state", "running", 0, 1500);
		if (r < 0) {
			bad++;
			cmd("stop");
		}
	}
	check(!bad, "run-timed right after run-to-rel-pos never ended: %d of 30", bad);
}

static void test_hotplug(void)
{
	int i, ok = 0;

	for (i = 0; i < 5; i++) {
		if (wait_dev("tacho-motor", 1, 3000) < 0)
			break;
		wr(at("speed_sp"), "400");
		cmd("run-forever");
		motor_plug(0);
		touch_plug(1);
		if (wait_dev("tacho-motor", 0, 3000) < 0)
			break;
		motor_plug(1);
		touch_plug(0);
		ok++;
	}
	check(ok == 5, "motor and sensor replugged %d of 5 times while running", ok);
	if (find("tacho-motor")) {
		wait_dev("tacho-motor", 1, 3000);
		cmd("stop");
	}
}

static void *swap_device(void *arg)
{
	while (!stop_threads)
		wr(arg, "lego-ev3-l-motor");
	return NULL;
}

/* set_device replaces the motor while it is being unplugged */
static void test_set_device(void)
{
	char path[450] = "";
	struct dirent *e;
	DIR *d = opendir("/sys/class/lego-port");
	pthread_t t;
	int i;

	while (d && (e = readdir(d))) {
		snprintf(dev, sizeof(dev), "/sys/class/lego-port/%s", e->d_name);
		if (e->d_name[0] != '.' && strstr(get("address"), "out"))
			snprintf(path, sizeof(path), "%s/set_device", dev);
	}
	stop_threads = 0;
	pthread_create(&t, NULL, swap_device, path);
	for (i = 0; i < 6; i++) {
		motor_plug(i & 1);
		msleep(700);
	}
	stop_threads = 1;
	pthread_join(t, NULL);
	motor_plug(1);
	check(wait_dev("tacho-motor", 1, 5000) >= 0, "motor survives set_device while replugging");
}

static void test_modes(void)
{
	char port[2][300];
	struct dirent *e;
	DIR *d = opendir("/sys/class/lego-port");
	int i = 0;

	while (d && (e = readdir(d)) && i < 2)
		if (e->d_name[0] != '.') {
			snprintf(port[i], 300, "/sys/class/lego-port/%s", e->d_name);
			strcpy(dev, port[i]);
			printf("INFO %s %s modes=%s status=%s\n", e->d_name, get("address"), get("modes"), get("status"));
			i++;
		}
	for (i = 0; i < 2; i++) {
		strcpy(dev, port[i]);
		if (!strstr(get("address"), "out"))
			continue;
		check(wr(at("mode"), "dc-motor") > 0 && wait_dev("dc-motor", 1, 1000) >= 0, "dc-motor mode");
		wr(at("duty_cycle_sp"), "60");
		wr(at("ramp_up_sp"), "200");
		cmd("run-forever");
		msleep(600);
		check(num("duty_cycle") == 60, "dc motor duty %s state '%s'", get("duty_cycle"), get("state"));
		wr(at("time_sp"), "200");
		cmd("run-timed");
		msleep(500);
		check(num("duty_cycle") == 0, "dc motor stops after run-timed: duty %s", get("duty_cycle"));
		strcpy(dev, port[i]);
		check(wr(at("mode"), "led") > 0 && !find("dc-motor"), "led mode");
		strcpy(dev, port[i]);
		wr(at("mode"), "auto");
		check(wait_dev("tacho-motor", 1, 3000) >= 0, "back to auto mode");
	}
}

/* finds the port and writes to one of its attributes */
static int port_set(const char *port, const char *attr, const char *value)
{
	char path[450];
	struct dirent *e;
	DIR *d = opendir("/sys/class/lego-port");
	int r = -ENOENT;

	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(dev, sizeof(dev), "/sys/class/lego-port/%s", e->d_name);
		if (strcmp(get("address"), port))
			continue;
		snprintf(path, sizeof(path), "%s/%s", dev, attr);
		r = wr(path, "%s", value);
		break;
	}
	if (d)
		closedir(d);
	return r;
}

/* every motor that the port can recognize or that can be chosen by hand */
static void test_kinds_motor(void)
{
	static const char *const by_hand[] = { "lego-nxt-motor", "act-l12-ev3-50", "act-l12-ev3-100" };
	int t, i, p0, p1, low = 100, high = -100;

	motor_plug(0);
	wait_dev("tacho-motor", 0, 3000);
	msleep(500);
	mv(2, 350);
	t = wait_dev("tacho-motor", 1, 3000);
	check(t >= 0 && !strcmp(get("driver_name"), "lego-ev3-m-motor"),
	      "medium motor detected after %d ms: %s", t, get("driver_name"));
	if (t < 0)
		return;
	msleep(100);
	wr(at("stop_action"), "hold");
	wr(at("speed_sp"), "600");
	wr(at("position_sp"), "360");
	p0 = num("position");
	cmd("run-to-rel-pos");
	msleep(50);
	t = poll_attr("state", "running", 0, 5000);
	msleep(300);
	p1 = num("position");
	check(t > 400 && t < 1600 && abs(p1 - p0 - 360) <= 5,
	      "medium motor moved by %d in %d ms (wanted 360)", p1 - p0, t);
	for (i = 0; i < 20; i++, msleep(20))
		if (abs(num("position") - p1) > 2)
			break;
	check(i == 20, "medium motor holds its position");
	cmd("run-forever");
	msleep(1000);
	for (i = 0; i < 50; i++, msleep(10)) {
		t = num("duty_cycle");
		low = t < low ? t : low;
		high = t > high ? t : high;
	}
	check(high - low <= 10 && low > 0, "medium motor runs evenly, power %d to %d %%", low, high);
	wr(at("stop_action"), "coast");
	cmd("stop");

	for (i = 0; i < 3; i++) {
		t = port_set("ev3-ports:outA", "set_device", by_hand[i]);
		check(t > 0 && wait_dev("tacho-motor", 1, 2000) >= 0 && !strcmp(get("driver_name"), by_hand[i]),
		      "%s chosen by hand (%d)", by_hand[i], t);
		msleep(100);
		wr(at("duty_cycle_sp"), "50");
		p0 = num("position");
		cmd("run-direct");
		msleep(300);
		p1 = num("position");
		cmd("stop");
		check(abs(p1 - p0) > 20, "%s turns: %d -> %d", by_hand[i], p0, p1);
	}
	motor_plug(0);
	check(wait_dev("tacho-motor", 0, 3000) >= 0, "motor removed");
	msleep(500);
	motor_plug(1);
	wait_dev("tacho-motor", 1, 3000);
}

static void pull(int line, int value) { wr(MOCK "pull", "%d %d", line, value); }

static void unplug(void)
{
	wr(MOCK "i2c_sensor", "0");
	mv(0, 5000);
	mv(1, 0);
	pull(1, 1);
	pull(2, 1);
	pull(3, 0);
	wait_dev("lego-sensor", 0, 3000);
	msleep(300);
}

/* goes through all modes of the sensor, returns how many do not work */
static int bad_modes(int *count)
{
	char modes[4096], *m, *s;
	int bad = 0;

	*count = 0;
	strcpy(modes, get("modes"));
	for (m = strtok_r(modes, " ", &s); m; m = strtok_r(NULL, " ", &s)) {
		int r = wr(at("mode"), "%s", m);

		msleep(30);
		++*count;
		if (r < 0 || strcmp(get("mode"), m) || num("num_values") < 1 || get("value0")[0] == 'E') {
			printf("INFO mode %s: write %d, mode %s, %s values, value0 %s\n",
			       m, r, get("mode"), get("num_values"), get("value0"));
			bad++;
		}
	}
	return bad;
}

static void test_kinds_analog(void)
{
	static const struct { const char *name; int pin1, pin2, pin5, pin6; } nxt[] = {
		{ "lego-nxt-touch", 5000, 0, 1, 0 },
		{ "lego-nxt-light", 2000, 0, 0, 0 },
		{ "nxt-analog", 2000, 0, 0, 1 },
	};
	/* the resistor in the plug says which sensor it is */
	static const int id[] = { 206, 417, 575, 833, 1063, 1241, 1403, 1599, 1795, 2024, 2204, 2382, 2619, 2826 };
	char names[1024], want[32], *n, *s;
	int i, t, count, bad;

	for (i = 0; i < 3; i++) {
		unplug();
		mv(0, nxt[i].pin1);
		pull(2, nxt[i].pin5);
		pull(3, nxt[i].pin6);
		pull(1, nxt[i].pin2);
		t = wait_dev("lego-sensor", 1, 3000);
		check(t >= 0 && !strcmp(get("driver_name"), nxt[i].name), "%s detected after %d ms: %s",
		      nxt[i].name, t, get("driver_name"));
		if (t >= 0) {
			bad = bad_modes(&count);
			check(!bad, "%s: %d of %d modes failed", nxt[i].name, bad, count);
		}
	}

	rd("/sys/bus/lego/drivers/nxt-analog-sensor/driver_names", names, sizeof(names));
	for (n = strtok_r(names, " \n", &s); n; n = strtok_r(NULL, " \n", &s)) {
		t = port_set("ev3-ports:in1", "set_device", n);
		if (t < 0 || wait_dev("lego-sensor", 1, 2000) < 0) {
			check(0, "%s chosen by hand (%d)", n, t);
			continue;
		}
		bad = bad_modes(&count);
		check(!strcmp(get("driver_name"), n) && !bad, "%s chosen by hand, %d of %d modes failed", n, bad, count);
	}

	for (i = 0; i < 14; i++) {
		unplug();
		mv(1, 1000);
		mv(0, id[i]);
		snprintf(want, sizeof(want), i == 1 ? "lego-ev3-touch" : "ev3-analog-%02d", i + 1);
		t = wait_dev("lego-sensor", 1, 3000);
		check(t >= 0 && !strcmp(get("driver_name"), want), "resistor %d mV is %s: %s", id[i], want, get("driver_name"));
	}
	unplug();
}

static void i2c_text(int reg, const char *text)
{
	int b[8] = { 0 }, i;

	for (i = 0; i < 8 && text[i]; i++)
		b[i] = text[i];
	wr(MOCK "i2c_sensor", "%d %d %d %d %d %d %d %d %d", reg, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}

static void i2c_sensor(int address, const char *vendor, const char *product)
{
	wr(MOCK "i2c_sensor", "%d", address);
	i2c_text(0x00, "V1.0");
	i2c_text(0x08, vendor);
	i2c_text(0x10, product);
	wr(MOCK "i2c_sensor", "0x42 123 45 67 89");
}

static void i2c_plug(void)
{
	mv(0, 5000);
	pull(1, 0);
	pull(2, 1);
	pull(3, 1);
}

static void test_kinds_i2c(void)
{
	static char known[4096], first[96][40];
	static const char bus[] = "/sys/bus/i2c/devices/i2c-3/";
	char file[100], b[64], *l, *s, *vendor, *product;
	unsigned long starts, wrong;
	long shortest;
	int t, i, n = 0, bad, count, broken = 0;

	/* the sensor with the most special needs, recognized like on a real brick */
	unplug();
	i2c_sensor(1, "LEGO", "Sonar");
	i2c_plug();
	t = wait_dev("lego-sensor", 1, 8000);
	check(t >= 0, "NXT ultrasonic sensor detected after %d ms", t);
	if (t >= 0) {
		check(!strcmp(get("driver_name"), "lego-nxt-us") && !strcmp(get("address"), "ev3-ports:in1:i2c1") &&
		      !strcmp(get("fw_version"), "V1.0"), "it is %s at %s, version %s",
		      get("driver_name"), get("address"), get("fw_version"));
		msleep(300);
		check(num("value0") == 123, "distance %s", get("value0"));
		wr(MOCK "i2c_sensor", "0x42 77");
		msleep(300);
		check(num("value0") == 77, "new distance %s", get("value0"));
		bad = bad_modes(&count);
		check(!bad, "%d of %d modes failed", bad, count);
		msleep(3000);
		check(find("lego-sensor"), "the sensor stays connected while it is used");
		rd(MOCK "i2c_sensor", b, sizeof(b));
		starts = wrong = shortest = 0;
		sscanf(b, "%lu %lu %ld", &starts, &wrong, &shortest);
		check(starts > 20 && !wrong, "%lu messages, %lu starts without a stop", starts, wrong);
		check(shortest >= 95, "the fastest clock took %ld us (9600 Hz is 104)", shortest);
		unplug();
		check(!find("lego-sensor"), "the sensor was removed");
	}

	/* two sensors of LEGO without a name inside */
	i2c_sensor(0x4c, "", "");
	i2c_plug();
	t = wait_dev("lego-sensor", 1, 8000);
	check(t >= 0 && !strcmp(get("driver_name"), "lego-nxt-temp"), "temperature sensor: %s", get("driver_name"));
	unplug();
	i2c_sensor(2, "", "");
	i2c_plug();
	t = wait_dev("lego-sensor", 1, 8000);
	check(t >= 0 && !strcmp(get("driver_name"), "lego-power-storage"), "energy meter: %s", get("driver_name"));
	unplug();

	/* all the others, connected by a program */
	check(port_set("ev3-ports:in1", "mode", "other-i2c") > 0, "mode other-i2c");
	pull(3, 1);
	rd(MOCK "i2c_known", known, sizeof(known));
	for (l = strtok_r(known, "\n", &s); l; l = strtok_r(NULL, "\n", &s)) {
		vendor = strchr(l, '|');
		*vendor++ = 0;
		product = strchr(vendor, '|');
		snprintf(first[n], sizeof(first[n]), "%s", vendor);
		*product++ = 0;
		for (i = 0; *vendor && *product && i < n; i++)
			if (!strcmp(first[i], first[n]))
				printf("INFO %s has the same name inside as another sensor: %s\n", l, first[n]);
		n++;

		i2c_sensor(1, vendor, product);
		wr(MOCK "i2c_sensor", "0x18 %d %d %d", 'C', 'H', '1');
		snprintf(file, sizeof(file), "%snew_device", bus);
		i = wr(file, "%s 0x01", l);
		if (i < 0 || wait_dev("lego-sensor", 1, 3000) < 0) {
			check(0, "%s (%d)", l, i);
			broken++;
		} else {
			/* a multiplexer adds the sensors behind it */
			for (i = 0; i < 1000 && strcmp(get("driver_name"), l); i++)
				snprintf(dev, sizeof(dev), "/sys/class/lego-sensor/sensor%d", i);
			bad = bad_modes(&count);
			check(!strcmp(get("driver_name"), l) && !bad && count, "%s: %d of %d modes failed", l, bad, count);
		}
		snprintf(file, sizeof(file), "%sdelete_device", bus);
		wr(file, "0x01");
		wait_dev("lego-sensor", 0, 2000);
	}
	check(n > 25 && !broken, "%d kinds of I2C sensors tried, %d not found", n, broken);
	port_set("ev3-ports:in1", "mode", "auto");
	unplug();
}

static void test_battery(void)
{
	static const char b[] = "/sys/class/power_supply/lego-ev3-battery/";
	char path[100], v[32], c[32];

	mv(4, 3700);
	mv(5, 150);
	msleep(50);
	snprintf(path, sizeof(path), "%svoltage_now", b);
	rd(path, v, sizeof(v));
	snprintf(path, sizeof(path), "%scurrent_now", b);
	rd(path, c, sizeof(c));
	check(atoi(v) > 7400000 && atoi(v) < 7500000 && atoi(c) > 190000 && atoi(c) < 210000,
	      "battery %s uV, %s uA", v, c);
}

static int uart_fd;

/* the sensor changes into another one */
static void test_kinds_uart(void)
{
	static const char *const names[] = { "lego-ev3-us", "lego-ev3-gyro", "lego-ev3-ir", "ev3-uart-99" };
	char b[4], modes[512], *m, *s;
	int ldisc = N_LEGOEV3, i, j, fd, n, bad, count;
	struct termios tio;

	uart_fd = open("/dev/ttyAMA1", O_RDWR | O_NOCTTY);
	if (uart_fd < 0 || tcgetattr(uart_fd, &tio))
		return;
	cfmakeraw(&tio);
	cfsetspeed(&tio, B2400);
	tcsetattr(uart_fd, TCSAFLUSH, &tio);
	ioctl(uart_fd, TIOCSETD, &ldisc);
	check(wait_dev("lego-sensor", 1, 8000) >= 0, "sensor connected: %s", get("driver_name"));
	for (i = 0; i < 4; i++) {
		memset(b, 0x78, 4);
		msleep(300);
		fd = open(at("direct"), O_WRONLY);
		n = write(fd, b, 4);
		close(fd);
		for (n = 0; n < 400; n++, msleep(20))
			if (find("lego-sensor") && !strcmp(get("driver_name"), names[i]))
				break;
		check(n < 400, "sensor changed to %s: %s", names[i], get("driver_name"));
		if (n == 400)
			break;
		msleep(500);
		strcpy(modes, get("modes"));
		bad = count = 0;
		for (m = strtok_r(modes, " ", &s); m; m = strtok_r(NULL, " ", &s), count++) {
			n = wr(at("mode"), "%s", m);
			msleep(200);
			for (j = 0; n > 0 && j < num("num_values"); j++) {
				char value[16];

				snprintf(value, sizeof(value), "value%d", j);
				if (num(value) != 10 * (count + 1) + j)
					n = -j - 1;
			}
			if (n <= 0) {
				printf("INFO %s mode %s: %d, value0 %s of %s\n", names[i], m, n, get("value0"), get("num_values"));
				bad++;
			}
		}
		check(!bad && count, "%s: %d of %d modes failed", names[i], bad, count);
	}
	close(uart_fd);
}

static void test_uart(void)
{
	int ldisc = N_LEGOEV3, t, i, r, fd;
	struct termios tio;
	char b[40];
	long a;

	uart_fd = open("/dev/ttyAMA1", O_RDWR | O_NOCTTY);
	if (uart_fd >= 0 && !tcgetattr(uart_fd, &tio)) {
		cfmakeraw(&tio);
		cfsetspeed(&tio, B2400);
		tcsetattr(uart_fd, TCSAFLUSH, &tio);
	}
	if (uart_fd < 0 || ioctl(uart_fd, TIOCSETD, &ldisc)) {
		check(0, "attach line discipline: %s", strerror(errno));
		return;
	}
	t = wait_dev("lego-sensor", 1, 8000);
	check(t >= 0, "uart sensor handshake done after %d ms", t);
	if (t < 0)
		return;
	check(!strcmp(get("driver_name"), "lego-ev3-color"), "driver_name=%s modes=%s", get("driver_name"), get("modes"));
	msleep(400);
	check(num("value0") == 42, "mode %s value0=%s units=%s", get("mode"), get("value0"), get("units"));
	t = now_ms();
	r = wr(at("mode"), "RGB-RAW");
	t = now_ms() - t;
	msleep(150);
	check(r > 0 && !strcmp(get("mode"), "RGB-RAW"), "mode switch took %d ms -> %s", t, get("mode"));
	check(num("value0") == 101 && num("value1") == 202 && num("value2") == 303,
	      "rgb values %s %s %s format %s", get("value0"), get("value1"), get("value2"), get("bin_data_format"));
	a = align_faults();
	for (i = 0; i < 100; i++)
		get("value1");
	check(align_faults() - a == 0, "unaligned kernel accesses for 100 reads: %ld", align_faults() - a);

	memset(b, 0x5a, sizeof(b));
	fd = open(at("direct"), O_WRONLY);
	r = write(fd, b, 32);
	close(fd);
	msleep(200);
	check(r == 32, "32 byte direct write returned %d", r);
	msleep(200);
	printf("INFO last-write-len value3=%s\n", get("value3"));

	/* sensor drops out and comes back */
	memset(b, 0x77, 4);
	fd = open(at("direct"), O_WRONLY);
	r = write(fd, b, 4);
	close(fd);
	msleep(300);
	for (t = now_ms(), i = -1; now_ms() - t < 8000; msleep(20))
		if (num("value3") == 1) {	/* second life of the sensor */
			i = now_ms() - t;
			break;
		}
	msleep(800);
	check(i >= 0 && !strcmp(get("mode"), "RGB-RAW"), "reconnected, mode restored: %s", get("mode"));
	t = now_ms();
	close(uart_fd);
	t = now_ms() - t;
	check(!find("lego-sensor"), "detached in %d ms", t);
}

static long pwm_updates(void)
{
	char b[64];

	rd(MOCK "pwm_updates", b, sizeof(b));
	return atol(b);
}

static void test_sound(void)
{
	long n0 = pwm_updates(), n = n0, v, start = 0, end = 0;
	int status = -1;
	pid_t pid = fork();

	if (!pid) {
		execlp("aplay", "aplay", "-q", "-D", "hw:0,0", "-t", "raw", "-f",
		       "S16_LE", "-c", "1", "-r", "16000", "/tmp/tone.raw", NULL);
		_exit(127);
	}
	while (waitpid(pid, &status, WNOHANG) == 0) {
		v = pwm_updates();
		if (v != n) {
			end = now_ms();
			/* the first update only wakes the amplifier up */
			if (!start && v > n0 + 100)
				start = end;
			n = v;
		}
		msleep(10);
	}
	n = pwm_updates() - n0;
	check(status == 0, "aplay returned %d", status);
	/* QEMU is too slow for 16000 interrupts per second to judge the speed */
	printf("INFO 1 s of sound took %ld ms\n", end - start);
	/* samples that come too late are skipped, so a slow computer writes less of them */
	check(n > 1000 && n < 16200, "samples written to the speaker: %ld", n);
	check(end - start > 900 && end - start < 1200, "the sound has the right speed: %ld ms", end - start);
}

static void test_idle(void)
{
	long i0, c0, i1, c1;

	motor_plug(1);
	wait_dev("tacho-motor", 1, 3000);
	msleep(500);
	cpustat(&i0, &c0);
	sleep(5);
	cpustat(&i1, &c1);
	printf("INFO idle with motor: %ld interrupts/s, %ld context switches/s\n", (i1 - i0) / 5, (c1 - c0) / 5);
	motor_plug(0);
}

static void show_dmesg(void)
{
	static char b[1 << 17];
	int n = klogctl(3, b, sizeof(b) - 1), bad = 0;
	char *l, *s;

	b[n > 0 ? n : 0] = 0;
	for (l = strtok_r(b, "\n", &s); l; l = strtok_r(NULL, "\n", &s))
		if (strstr(l, "WARNING:") || strstr(l, "BUG") || strstr(l, "Oops") ||
		    strstr(l, "Unable to handle") || strstr(l, "Unhandled") || strstr(l, "Call trace") ||
		    strstr(l, "refcount")) {
			bad++;
			printf("KMSG %s\n", l);
		}
	check(!bad, "kernel log clean (%d bad lines)", bad);
}

int main(int argc, char **argv)
{
	const char *only = argc > 1 ? argv[1] : "";

	setvbuf(stdout, NULL, _IOLBF, 0);
	wr("/proc/cpu/alignment", "2");
	msleep(500);
#define RUN(n) do { if (!*only || strstr(only, #n)) { printf("== " #n "\n"); test_##n(); } } while (0)
	RUN(touch);
	RUN(motor);
	RUN(pru);
	RUN(motor_stress);
	RUN(hotplug);
	RUN(set_device);
	RUN(modes);
	RUN(idle);
	RUN(uart);
	RUN(kinds_uart);
	RUN(kinds_motor);
	RUN(kinds_analog);
	RUN(kinds_i2c);
	RUN(battery);
	/* last: lockdep reports the PWM core here and turns itself off */
	RUN(sound);
	show_dmesg();
	printf("RESULT %d failures\n", failures);
	return failures;
}
