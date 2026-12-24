/* JNI side of dev.bricked.internal.io.EV3NativeBridge, a thin layer over the C API
 * of libev3core. Motor ports are 0-3 (A-D), sensor ports 0-3 (S1-S4), the
 * functions port* take 0-7 in the same order as libev3core (sensors first). */
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <ev3/c_api.h>

#define JAVA(type, name) JNIEXPORT type JNICALL Java_dev_bricked_internal_io_EV3NativeBridge_##name
#define ENV JNIEnv *env, jclass cls
#define UNUSED (void)env, (void)cls
#define MOTOR(port) ((port) + 4)

typedef int (*text_fn)(int port, char *out, size_t size);

static jstring port_text(JNIEnv *env, text_fn fn, int port) {
    char buf[512] = "";
    if (port < 0 || port > 7 || fn(port, buf, sizeof buf) <= 0) return NULL;
    return (*env)->NewStringUTF(env, buf);
}

/* ------------------------------------------------------------------ general */

JAVA(jstring, lastError)(ENV) {
    (void)cls;
    char buf[256] = "";
    ev3_c_last_error(buf, sizeof buf);
    return (*env)->NewStringUTF(env, buf);
}

/* ------------------------------------------------------------------ display */

JAVA(jboolean, lcdInit)(ENV) {
    UNUSED;
    return ev3_c_display_is_available();
}

/* buffer: 1 bit per pixel, 24 bytes per row, rows from..to (both included) */
JAVA(void, lcdFlush)(ENV, jbyteArray buffer, jint from, jint to) {
    (void)cls;
    static uint8_t rows[128][24];
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    if (from < 0) from = 0;
    if (to > 127) to = 127;
    if (!buffer || from > to || (*env)->GetArrayLength(env, buffer) < (to + 1) * 24) return;
    pthread_mutex_lock(&lock);
    (*env)->GetByteArrayRegion(env, buffer, from * 24, (to - from + 1) * 24, (jbyte *)rows[from]);
    ev3_c_display_show(rows[0], from, to);
    pthread_mutex_unlock(&lock);
}

/* ------------------------------------------------------------------- motors */

JAVA(jboolean, motorConnected)(ENV, jint port) { UNUSED; return ev3_c_motor_connected(MOTOR(port)); }
JAVA(jstring, motorDriver)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_motor_get_name, MOTOR(port)); }
JAVA(jint, motorGetTacho)(ENV, jint port) { UNUSED; return ev3_c_motor_get_position(MOTOR(port)); }
JAVA(jint, motorGetSpeed)(ENV, jint port) { UNUSED; return ev3_c_motor_get_speed(MOTOR(port)); }
JAVA(jint, motorGetMaxSpeed)(ENV, jint port) { UNUSED; return ev3_c_motor_get_max_speed(MOTOR(port)); }
JAVA(jboolean, motorIsRunning)(ENV, jint port) { UNUSED; return ev3_c_motor_is_running(MOTOR(port)); }
JAVA(jboolean, motorIsStalled)(ENV, jint port) { UNUSED; return ev3_c_motor_is_stalled(MOTOR(port)); }
JAVA(jboolean, motorSetPwm)(ENV, jint port, jint duty) { UNUSED; return ev3_c_motor_run_direct(MOTOR(port), duty); }
JAVA(jboolean, motorStop)(ENV, jint port, jint action) { UNUSED; return ev3_c_motor_stop(MOTOR(port), action); }
JAVA(jboolean, motorResetPosition)(ENV, jint port) { UNUSED; return ev3_c_motor_reset_position(MOTOR(port), 0); }
JAVA(jboolean, motorSetRamp)(ENV, jint port, jint up, jint down) { UNUSED; return ev3_c_motor_set_ramp(MOTOR(port), up, down); }
JAVA(jboolean, motorRunForever)(ENV, jint port, jint speed) { UNUSED; return ev3_c_motor_run(MOTOR(port), speed); }
JAVA(jboolean, motorRunTo)(ENV, jint port, jint speed, jint target, jint action) {
    UNUSED;
    return ev3_c_motor_run_target(MOTOR(port), target, speed, action);
}
JAVA(jboolean, motorWait)(ENV, jint port, jint timeout) { UNUSED; return ev3_c_motor_wait(MOTOR(port), timeout); }

JAVA(void, motorGetAllTacho)(ENV, jintArray out) {
    (void)cls;
    jint values[4];
    if (!out || (*env)->GetArrayLength(env, out) < 4) return;
    for (int i = 0; i < 4; i++) values[i] = ev3_c_motor_get_position(MOTOR(i));
    (*env)->SetIntArrayRegion(env, out, 0, 4, values);
}

/* ------------------------------------------------------------ sensors, ports */

JAVA(jboolean, sensorConnected)(ENV, jint port) { UNUSED; return ev3_c_sensor_connected(port); }
JAVA(jstring, sensorDriver)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_sensor_get_name, port); }
JAVA(jstring, sensorModes)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_sensor_get_modes, port); }
JAVA(jstring, sensorMode)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_sensor_get_mode, port); }
JAVA(jstring, sensorUnits)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_sensor_get_units, port); }
JAVA(jfloat, sensorFloat)(ENV, jint port, jint index) { UNUSED; return ev3_c_sensor_get_float_value(port, index); }
JAVA(jstring, portStatus)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_port_get_status, port); }
JAVA(jstring, portMode)(ENV, jint port) { (void)cls; return port_text(env, ev3_c_port_get_mode, port); }

JAVA(jboolean, sensorSetMode)(ENV, jint port, jstring mode) {
    (void)cls;
    const char *text = mode ? (*env)->GetStringUTFChars(env, mode, NULL) : NULL;
    if (!text) return JNI_FALSE;
    const jboolean ok = ev3_c_sensor_set_mode(port, text);
    (*env)->ReleaseStringUTFChars(env, mode, text);
    return ok;
}

JAVA(jboolean, portSetMode)(ENV, jint port, jstring mode) {
    (void)cls;
    const char *text = mode ? (*env)->GetStringUTFChars(env, mode, NULL) : NULL;
    if (!text) return JNI_FALSE;
    const jboolean ok = ev3_c_port_set_mode(port, text);
    (*env)->ReleaseStringUTFChars(env, mode, text);
    return ok;
}

/* All values of the current mode, returns their number (0 = nothing connected) */
JAVA(jint, sensorRead)(ENV, jint port, jintArray out) {
    (void)cls;
    int32_t values[8];
    if (!out) return 0;
    const jsize size = (*env)->GetArrayLength(env, out);
    jint count = (jint)ev3_c_sensor_get_values(port, values, 8);
    if (count > size) count = size;
    if (count > 0) (*env)->SetIntArrayRegion(env, out, 0, count, (const jint *)values);
    return count;
}

/* Returns 0 or errno. address is the 8-bit one, as in data sheets of NXT sensors. */
JAVA(jint, i2cTransaction)(ENV, jint port, jint address, jbyteArray write, jint write_off, jint write_len,
                           jbyteArray read, jint read_off, jint read_len) {
    (void)cls;
    uint8_t in[256], out[256];
    if (port < 0 || port > 3 || write_len < 0 || read_len < 0 || write_len > 256 || read_len > 256) return EINVAL;
    if (write_len) {
        (*env)->GetByteArrayRegion(env, write, write_off, write_len, (jbyte *)out);
        if ((*env)->ExceptionCheck(env)) return EINVAL;
    }
    struct i2c_msg msg[2];
    struct i2c_rdwr_ioctl_data transfer = {msg, 0};
    if (write_len) msg[transfer.nmsgs++] = (struct i2c_msg){(uint16_t)(address >> 1), 0, (uint16_t)write_len, out};
    if (read_len) msg[transfer.nmsgs++] = (struct i2c_msg){(uint16_t)(address >> 1), I2C_M_RD, (uint16_t)read_len, in};
    if (!transfer.nmsgs) return 0;

    /* The adapter disappears with the mode of the port, so a kept descriptor may
     * be stale; then it is opened once more. */
    static int fds[4] = {-1, -1, -1, -1};
    static pthread_mutex_t locks[4] = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
                                       PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER};
    int error = 0;
    pthread_mutex_lock(&locks[port]);
    for (int attempt = 0; attempt < 2; attempt++) {
        if (fds[port] < 0) {
            char path[16];
            snprintf(path, sizeof path, "/dev/i2c-%d", (int)port + 3);
            fds[port] = open(path, O_RDWR | O_CLOEXEC);
        }
        error = fds[port] < 0 || ioctl(fds[port], I2C_RDWR, &transfer) < 0 ? errno : 0;
        if (error != ENODEV) break;
        if (fds[port] >= 0) close(fds[port]);
        fds[port] = -1;
    }
    pthread_mutex_unlock(&locks[port]);
    if (!error && read_len) (*env)->SetByteArrayRegion(env, read, read_off, read_len, (jbyte *)in);
    return error;
}

/* Raw serial line of a sensor port in the mode "other-uart": descriptor or -errno */
JAVA(jint, uartOpen)(ENV, jint port) {
    UNUSED;
    static const char *const tty[4] = {"/dev/ttyS1", "/dev/ttyS0", "/dev/ttySU1", "/dev/ttySU0"};
    if (port < 0 || port > 3) return -EINVAL;
    const int fd = open(tty[port], O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

JAVA(jint, uartSetSpeed)(ENV, jint fd, jint baud) {
    UNUSED;
    static const struct { int baud; speed_t speed; } speeds[] = {
        {2400, B2400}, {4800, B4800}, {9600, B9600}, {19200, B19200}, {38400, B38400},
        {57600, B57600}, {115200, B115200}, {230400, B230400}, {460800, B460800}};
    for (size_t i = 0; i < sizeof speeds / sizeof *speeds; i++) {
        if (speeds[i].baud != baud) continue;
        struct termios t;
        if (tcgetattr(fd, &t)) return errno;
        cfmakeraw(&t);
        t.c_cflag |= CLOCAL | CREAD;
        cfsetspeed(&t, speeds[i].speed);
        return tcsetattr(fd, TCSANOW, &t) ? errno : 0;
    }
    return EINVAL;
}

/* Never waits: number of bytes, 0 = nothing now, or -errno */
JAVA(jint, uartRead)(ENV, jint fd, jbyteArray buf, jint off, jint len) {
    (void)cls;
    jbyte data[256];
    const ssize_t n = read(fd, data, len < 256 ? (size_t)len : 256);
    if (n < 0) return errno == EAGAIN ? 0 : -errno;
    (*env)->SetByteArrayRegion(env, buf, off, (jsize)n, data);
    return (jint)n;
}

JAVA(jint, uartWrite)(ENV, jint fd, jbyteArray buf, jint off, jint len) {
    (void)cls;
    jbyte data[256];
    if (len > 256) len = 256;
    (*env)->GetByteArrayRegion(env, buf, off, len, data);
    if ((*env)->ExceptionCheck(env)) return -EINVAL;
    const ssize_t n = write(fd, data, (size_t)len);
    return n < 0 ? (errno == EAGAIN ? 0 : -errno) : (jint)n;
}

JAVA(void, uartClose)(ENV, jint fd) { UNUSED; if (fd >= 0) close(fd); }

/* -------------------------------------------------- buttons, lights, battery */

/* The bits of dev.bricked.hardware.Button: up 1, enter 2, down 4, right 8, left 16, escape 32 */
static const jint button_bit[6] = {0x01, 0x04, 0x10, 0x08, 0x02, 0x20};

JAVA(jint, buttons)(ENV) {
    UNUSED;
    const int mask = ev3_c_button_get_pressed();
    jint result = 0;
    for (int i = 0; i < 6; i++)
        if (mask & (1 << i)) result |= button_bit[i];
    return result;
}

/* Next event: the bit of the button, shifted left by 8 for a release, 0 after the timeout */
JAVA(jint, buttonWait)(ENV, jint timeout) {
    UNUSED;
    const int event = ev3_c_button_wait_event(timeout);
    if (event < 0 || (event & 0x0f) > 5) return 0;
    return event & 0x10 ? button_bit[event & 0x0f] : button_bit[event & 0x0f] << 8;
}

/* Colors: 0 off, 1 green, 2 red, 3 orange */
JAVA(void, ledSet)(ENV, jint left, jint right) { UNUSED; ev3_c_led_set(left, right); }

JAVA(void, ledTrigger)(ENV, jstring trigger) {
    (void)cls;
    const char *text = trigger ? (*env)->GetStringUTFChars(env, trigger, NULL) : NULL;
    if (!text) return;
    ev3_c_led_set_trigger(text);
    (*env)->ReleaseStringUTFChars(env, trigger, text);
}

JAVA(jint, batteryGetMilliVolt)(ENV) { UNUSED; return ev3_c_battery_get_voltage_mv(); }
JAVA(jint, batteryGetMilliAmp)(ENV) { UNUSED; return ev3_c_battery_get_current_ma(); }

/* -------------------------------------------------------------------- sound */

JAVA(void, soundStartTone)(ENV, jint hz, jint ms, jint volume) { UNUSED; ev3_c_sound_start_tone(hz, ms, volume); }
JAVA(jboolean, soundIsPlaying)(ENV) { UNUSED; return ev3_c_sound_is_playing(); }
JAVA(jboolean, soundWait)(ENV, jint timeout) { UNUSED; return ev3_c_sound_wait(timeout); }
JAVA(void, soundStop)(ENV) { UNUSED; ev3_c_sound_stop(); }
JAVA(void, soundSetVolume)(ENV, jint volume) { UNUSED; ev3_c_sound_set_volume(volume); }
JAVA(jint, soundGetVolume)(ENV) { UNUSED; return ev3_c_sound_get_volume(); }

/* NULL, or the reason why the file cannot be played */
JAVA(jstring, soundStartFile)(ENV, jstring path) {
    (void)cls;
    const char *text = path ? (*env)->GetStringUTFChars(env, path, NULL) : NULL;
    if (!text) return NULL;
    char error[256] = "";
    if (!ev3_c_sound_start_file(text)) ev3_c_sound_last_error(error, sizeof error);
    (*env)->ReleaseStringUTFChars(env, path, text);
    return *error ? (*env)->NewStringUTF(env, error) : NULL;
}

/* ------------------------------------------------------------------ network */

/* Request and answer as UTF-8 bytes; NULL on an error, see lastError() */
JAVA(jbyteArray, netCall)(ENV, jbyteArray request) {
    (void)cls;
    char text[1024];
    char answer[8192];
    const jsize size = request ? (*env)->GetArrayLength(env, request) : 0;
    if (size <= 0 || size >= (jsize)sizeof text) return NULL;
    (*env)->GetByteArrayRegion(env, request, 0, size, (jbyte *)text);
    text[size] = 0;
    if (ev3_c_net_call(text, answer, sizeof answer) < 0) return NULL;
    const jsize length = (jsize)strlen(answer);
    jbyteArray result = (*env)->NewByteArray(env, length);
    if (result) (*env)->SetByteArrayRegion(env, result, 0, length, (const jbyte *)answer);
    return result;
}

/* ----------------------------------------------------------------- watchdog */

static void stop_motors(void) {
    for (int i = 0; i < 4; i++) ev3_c_motor_stop(MOTOR(i), 1);
    ev3_c_led_set(2, 2);
}

/* One thread for the whole life of the process; it sleeps until the watchdog is
 * armed and then exactly until the deadline. */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    bool started;
    int timeout_ms; /* 0 = off */
    struct timespec deadline;
} watchdog = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void watchdog_extend(void) {
    clock_gettime(CLOCK_MONOTONIC, &watchdog.deadline);
    watchdog.deadline.tv_sec += watchdog.timeout_ms / 1000;
    watchdog.deadline.tv_nsec += (watchdog.timeout_ms % 1000) * 1000000L;
    if (watchdog.deadline.tv_nsec >= 1000000000L) {
        watchdog.deadline.tv_sec++;
        watchdog.deadline.tv_nsec -= 1000000000L;
    }
}

static void *watchdog_main(void *arg) {
    (void)arg;
    pthread_mutex_lock(&watchdog.lock);
    for (;;) {
        if (!watchdog.timeout_ms) {
            pthread_cond_wait(&watchdog.changed, &watchdog.lock);
            continue;
        }
        struct timespec now, until = watchdog.deadline;
        pthread_cond_timedwait(&watchdog.changed, &watchdog.lock, &until);
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (!watchdog.timeout_ms || now.tv_sec < watchdog.deadline.tv_sec ||
            (now.tv_sec == watchdog.deadline.tv_sec && now.tv_nsec < watchdog.deadline.tv_nsec)) continue;
        watchdog.timeout_ms = 0;
        pthread_mutex_unlock(&watchdog.lock);
        fprintf(stderr, "Watchdog: the program does not respond, all motors were stopped\n");
        stop_motors();
        pthread_mutex_lock(&watchdog.lock);
    }
    return NULL;
}

JAVA(void, watchdogArm)(ENV, jint timeout_ms) {
    UNUSED;
    pthread_mutex_lock(&watchdog.lock);
    if (!watchdog.started) {
        pthread_condattr_t attr;
        pthread_t thread;
        pthread_condattr_init(&attr);
        pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        pthread_cond_init(&watchdog.changed, &attr);
        watchdog.started = pthread_create(&thread, NULL, watchdog_main, NULL) == 0;
        if (watchdog.started) pthread_detach(thread);
    }
    watchdog.timeout_ms = watchdog.started && timeout_ms > 0 ? timeout_ms : 0;
    watchdog_extend();
    if (watchdog.started) pthread_cond_signal(&watchdog.changed);
    pthread_mutex_unlock(&watchdog.lock);
}

JAVA(void, watchdogPet)(ENV) {
    UNUSED;
    pthread_mutex_lock(&watchdog.lock);
    watchdog_extend();
    pthread_mutex_unlock(&watchdog.lock);
}

JAVA(void, emergencyStopAll)(ENV) { UNUSED; stop_motors(); }
