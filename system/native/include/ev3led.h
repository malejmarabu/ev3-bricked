/* ev3led.h - the LEDs during the start and the shutdown */
#ifndef EV3LED_H
#define EV3LED_H

#include "ev3/c_api.h"
#include <fcntl.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>

enum { LED_OFF, LED_GREEN, LED_RED, LED_ORANGE }; /* as LedColor in the API */

static inline void ev3_led_write_trigger(const char *path, const char *trig) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)write(fd, trig, strlen(trig));
        close(fd);
    }
}

/* the LEDs beat like a heart */
static inline void ev3_led_heartbeat(int color) {
    ev3_c_led_set(color, color);
    if (color & LED_RED) {
        ev3_led_write_trigger("/sys/class/leds/led0:red:brick-status/trigger", "heartbeat");
        ev3_led_write_trigger("/sys/class/leds/led1:red:brick-status/trigger", "heartbeat");
    }
    if (color & LED_GREEN) {
        ev3_led_write_trigger("/sys/class/leds/led0:green:brick-status/trigger", "heartbeat");
        ev3_led_write_trigger("/sys/class/leds/led1:green:brick-status/trigger", "heartbeat");
    }
}

static volatile int g_boot_anim_running = 0;
static pthread_t g_boot_anim_th;

static inline void* boot_anim_worker(void* arg) {
    (void)arg;
    int step = 0;
    while (g_boot_anim_running) {
        static const unsigned char steps[8][2] = {
            {LED_GREEN, LED_OFF}, {LED_GREEN, LED_GREEN}, {LED_OFF, LED_GREEN}, {LED_OFF, LED_ORANGE},
            {LED_OFF, LED_RED}, {LED_RED, LED_RED}, {LED_RED, LED_OFF}, {LED_ORANGE, LED_OFF}};
        ev3_c_led_set(steps[step % 8][0], steps[step % 8][1]);
        step++;
        for (int i = 0; i < 10 && g_boot_anim_running; i++) usleep(10000); /* 100 ms, but stops at once */
    }
    return NULL;
}

static inline void ev3_boot_anim_start(void) {
    if (g_boot_anim_running) return;
    g_boot_anim_running = 1;
    if (pthread_create(&g_boot_anim_th, NULL, boot_anim_worker, NULL) != 0)
        g_boot_anim_running = 0;
}

static inline void ev3_boot_anim_stop(void) {
    if (!g_boot_anim_running) return;
    g_boot_anim_running = 0;
    pthread_join(g_boot_anim_th, NULL);
    ev3_c_led_set(LED_GREEN, LED_GREEN);
}

#endif
