/* bricked_anim.h — 1:1 C port animations BRICKED (boot, shutdown, reboot)
 * Matches strictly specification z deepseek_html_20261105_36ae2a.html
 */
#ifndef BRICKED_ANIM_H_INCLUDED
#define BRICKED_ANIM_H_INCLUDED

#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <unistd.h>
#include <time.h>

#include "lcd.h"

#define ANIM_W 178
#define ANIM_H 128

#define BW 4
#define BH 4
#define PITCH 5
#define LCOLS 4
#define LROWS 6
#define L_W (LCOLS * PITCH - 1) /* 19 */
#define L_GAP 2
#define TEXT_W (7 * L_W + 6 * L_GAP) /* 145 */
#define TEXT_H (LROWS * PITCH - 1)   /* 29 */
#define TEXT_X ((ANIM_W - TEXT_W) / 2) /* 16 */
#define TEXT_Y 33

#define PROG_W 160
#define PROG_H 8
#define PROG_CX (ANIM_W / 2) /* 89 */
#define PROG_CY_BELOW (TEXT_Y + TEXT_H + 15 + PROG_H / 2) /* 33 + 29 + 15 + 4 = 81 */

typedef struct {
    int x;
    int y;
    int li;
    int sIdx;
    double delay;
} brick_t;

static const char *BRICKED_LETTERS[7][6] = {
    /* 'B' */
    {"1111", "1001", "1110", "1001", "1001", "1111"},
    /* 'R' */
    {"1110", "1001", "1001", "1110", "1010", "1001"},
    /* 'I' */
    {"1111", "0010", "0010", "0010", "0010", "1111"},
    /* 'C' */
    {"1110", "1001", "1000", "1000", "1001", "1110"},
    /* 'K' */
    {"1001", "1010", "1100", "1100", "1010", "1001"},
    /* 'E' */
    {"1111", "1000", "1110", "1000", "1000", "1111"},
    /* 'D' */
    {"1111", "1001", "1001", "1001", "1001", "1111"}
};

static inline double anim_get_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1000000.0;
}

static inline void anim_sleep_ms(int ms) {
    if (ms > 0) usleep(ms * 1000);
}

static inline void anim_draw_brick(int tx, int ty, int size, int hsize) {
    if (size <= 0 || hsize <= 0) return;
    lcd_fill_rect(tx, ty, size, hsize, 1);
}

static inline int in_rounded(int dx, int dy, int w, int h, int r) {
    if (dx < 0 || dy < 0 || dx >= w || dy >= h) return 0;
    int min_dim = (w < h ? w : h) / 2;
    int rEff = (r < min_dim) ? r : min_dim;
    if (rEff <= 0) return 1;

    double px = (double) dx + 0.5;
    double py = (double) dy + 0.5;
    double ccx, ccy;

    if (dx < rEff && dy < rEff) {
        ccx = rEff;
        ccy = rEff;
    } else if (dx >= w - rEff && dy < rEff) {
        ccx = w - rEff;
        ccy = rEff;
    } else if (dx < rEff && dy >= h - rEff) {
        ccx = rEff;
        ccy = h - rEff;
    } else if (dx >= w - rEff && dy >= h - rEff) {
        ccx = w - rEff;
        ccy = h - rEff;
    } else {
        return 1;
    }

    double ddx = px - ccx;
    double ddy = py - ccy;
    return (ddx * ddx + ddy * ddy) <= (rEff * rEff);
}

static inline void anim_draw_bar(int cx, int cy, int barW, int barH, double fillProg) {
    int w = barW;
    int h = barH;
    if (w < 1 || h < 1) return;
    int x = cx - w / 2;
    int y = cy - h / 2;
    int r = h / 2;
    int use3Layer = (h >= 5);

    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            if (!in_rounded(dx, dy, w, h, r)) continue;

            if (!use3Layer) {
                int isOutline = !in_rounded(dx - 1, dy - 1, w - 2, h - 2, r - 1);
                if (isOutline) {
                    lcd_set_px(x + dx, y + dy, 1);
                } else {
                    int innerW = w - 2;
                    int fillW = (int) floor((double) innerW * fillProg);
                    if (dx - 1 < fillW) {
                        lcd_set_px(x + dx, y + dy, 1);
                    }
                }
                continue;
            }

            int isOutline = !in_rounded(dx - 1, dy - 1, w - 2, h - 2, r - 1);
            if (isOutline) {
                lcd_set_px(x + dx, y + dy, 1);
                continue;
            }
            int isGap = !in_rounded(dx - 2, dy - 2, w - 4, h - 4, r - 2);
            if (isGap) continue;

            int innerW = w - 4;
            int fillW = (int) floor((double) innerW * fillProg);
            if (dx - 2 < fillW) {
                lcd_set_px(x + dx, y + dy, 1);
            }
        }
    }
}

static inline int anim_get_bricks(brick_t *bricks, int max_b) {
    int count = 0;
    /* Deterministic pseudo-random seed */
    unsigned int rnd = 12345;
    for (int li = 0; li < 7; li++) {
        int sIdx = 0;
        for (int r = 0; r < LROWS; r++) {
            for (int c = 0; c < LCOLS; c++) {
                if (BRICKED_LETTERS[li][r][c] == '1') {
                    if (count < max_b) {
                        rnd = rnd * 1103515245 + 12345;
                        double jitter = (double) ((rnd / 65536) % 40);
                        bricks[count].x = TEXT_X + li * (L_W + L_GAP) + c * PITCH;
                        bricks[count].y = TEXT_Y + r * PITCH;
                        bricks[count].li = li;
                        bricks[count].sIdx = sIdx;
                        bricks[count].delay = (double) li * 80.0 + (double) sIdx * 12.0 + jitter;
                        count++;
                    }
                    sIdx++;
                }
            }
        }
    }
    return count;
}

static inline void anim_draw_bricks_static(const brick_t *bricks, int count) {
    for (int i = 0; i < count; i++) {
        anim_draw_brick(bricks[i].x, bricks[i].y, BW, BH);
    }
}

static inline double anim_ease_out_bounce(double x) {
    double n1 = 7.5625;
    double d1 = 2.75;
    if (x < 1.0 / d1) {
        return n1 * x * x;
    }
    if (x < 2.0 / d1) {
        x -= 1.5 / d1;
        return n1 * x * x + 0.75;
    }
    if (x < 2.5 / d1) {
        x -= 2.25 / d1;
        return n1 * x * x + 0.9375;
    }
    x -= 2.625 / d1;
    return n1 * x * x + 0.984375;
}

static inline void anim_bar_entrance(int cx, int cy, const brick_t *bricks, int count, double fillProg) {
    double p1 = 200.0;
    double t0 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t0;
        double tn = t / p1;
        if (tn > 1.0) tn = 1.0;
        double eased = 1.0 - pow(1.0 - tn, 3.0);
        int curW = (int) round((double) PROG_W * eased);
        if (curW < 2) curW = 2;
        lcd_clear();
        if (bricks) anim_draw_bricks_static(bricks, count);
        anim_draw_bar(cx, cy, curW, 2, fillProg);
        lcd_flush();
        if (tn >= 1.0) break;
        anim_sleep_ms(16);
    }

    double p2 = 280.0;
    double t1 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t1;
        double tn = t / p2;
        if (tn > 1.0) tn = 1.0;
        double eased = 1.0 - pow(1.0 - tn, 3.0);
        int curH = (int) round(2.0 + (double) (PROG_H - 2) * eased);
        lcd_clear();
        if (bricks) anim_draw_bricks_static(bricks, count);
        anim_draw_bar(cx, cy, PROG_W, curH, fillProg);
        lcd_flush();
        if (tn >= 1.0) break;
        anim_sleep_ms(16);
    }
}

static inline void anim_bar_drain(int cx, int cy, const brick_t *bricks, int count, double duration) {
    double t0 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t0;
        double tn = t / duration;
        if (tn > 1.0) tn = 1.0;
        double eased = tn * tn * tn;
        double prog = 1.0 - eased;
        lcd_clear();
        if (bricks) anim_draw_bricks_static(bricks, count);
        anim_draw_bar(cx, cy, PROG_W, PROG_H, prog);
        lcd_flush();
        if (tn >= 1.0) break;
        anim_sleep_ms(16);
    }
}

static inline void anim_bar_exit(int cx, int cy, const brick_t *bricks, int count, double fillProg) {
    double p1 = 160.0;
    double t0 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t0;
        double tn = t / p1;
        if (tn > 1.0) tn = 1.0;
        double eased = 1.0 - pow(1.0 - tn, 3.0);
        int curH = (int) round((double) PROG_H - (double) (PROG_H - 2) * eased);
        lcd_clear();
        if (bricks) anim_draw_bricks_static(bricks, count);
        anim_draw_bar(cx, cy, PROG_W, curH, fillProg);
        lcd_flush();
        if (tn >= 1.0) break;
        anim_sleep_ms(16);
    }

    double p2 = 200.0;
    double t1 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t1;
        double tn = t / p2;
        if (tn > 1.0) tn = 1.0;
        double eased = 1.0 - pow(1.0 - tn, 3.0);
        int curW = (int) round((double) PROG_W * (1.0 - eased));
        if (curW < 2) curW = 2;
        lcd_clear();
        if (bricks) anim_draw_bricks_static(bricks, count);
        anim_draw_bar(cx, cy, curW, 2, fillProg);
        lcd_flush();
        if (tn >= 1.0) break;
        anim_sleep_ms(16);
    }
    lcd_clear();
    if (bricks) anim_draw_bricks_static(bricks, count);
    lcd_flush();
}

static inline void anim_intro_build(const brick_t *bricks, int count) {
    double cx = (double) ANIM_W / 2.0;
    double cy = (double) ANIM_H / 2.0;
    double t0 = anim_get_time_ms();
    double dur = 500.0;
    double maxDelay = 200.0;
    double maxD = hypot((double) ANIM_W / 2.0, (double) ANIM_H / 2.0);

    double delays[128];
    for (int i = 0; i < count; i++) {
        double bx = (double) bricks[i].x + (double) BW / 2.0;
        double by = (double) bricks[i].y + (double) BH / 2.0;
        double d = hypot(bx - cx, by - cy);
        delays[i] = (1.0 - (d / maxD > 1.0 ? 1.0 : d / maxD)) * maxDelay;
    }

    for (int k = 0; k < 3; k++) {
        lcd_clear();
        int r = 1 + k;
        lcd_fill_rect((int) round(cx) - r, (int) round(cy) - r, r * 2, r * 2, 1);
        lcd_flush();
        anim_sleep_ms(50);
    }

    double total = dur + maxDelay + 50.0;
    while (1) {
        double t = anim_get_time_ms() - t0;
        if (t > total) break;
        lcd_clear();
        for (int i = 0; i < count; i++) {
            double localT = t - delays[i];
            if (localT < 0) continue;
            double prog = localT / dur;
            if (prog > 1.0) prog = 1.0;
            double eased = prog * prog * (3.0 - 2.0 * prog);

            double bx = (double) bricks[i].x + (double) BW / 2.0;
            double by = (double) bricks[i].y + (double) BH / 2.0;
            double nx = cx + (bx - cx) * eased;
            double ny = cy + (by - cy) * eased;
            int size = (int) round(1.0 + (double) (BW - 1) * eased);
            int hsize = (int) round(1.0 + (double) (BH - 1) * eased);
            if (size < 1) size = 1;
            if (hsize < 1) hsize = 1;

            lcd_fill_rect((int) round(nx - (double) size / 2.0),
                          (int) round(ny - (double) hsize / 2.0),
                          size, hsize, 1);
        }
        lcd_flush();
        anim_sleep_ms(16);
    }
    lcd_clear();
    anim_draw_bricks_static(bricks, count);
    lcd_flush();
}

/* Set by PID 1 when the target of MENU= does not report that it is ready. */
static volatile int anim_boot_stop = 0;

static inline int anim_boot_done(void) {
    return anim_boot_stop || access("/var/run/menu_ready", F_OK) == 0 || access("/var/run/menuexit", F_OK) == 0;
}

/* How much of the start is done. The menu writes BOOT_PROGRESS when it is loaded from the SD card. */
static inline double anim_boot_goal(void) {
    if (anim_boot_done()) return 1.0;
    return access("/var/run/boot_progress", F_OK) == 0 ? 0.9 : 0.6;
}

/* The bricks fly to the middle and get smaller. */
static inline void anim_collapse(const brick_t *bricks, int count, double duration) {
    double t0 = anim_get_time_ms();
    for (;;) {
        double p = (anim_get_time_ms() - t0) / duration;
        if (p >= 1.0) break;
        double eased = p * p * (3.0 - 2.0 * p);
        int size = (int) round(BW - (BW - 1) * eased);
        lcd_clear();
        for (int i = 0; i < count; i++)
            lcd_fill_rect((int) (bricks[i].x + (ANIM_W / 2 - bricks[i].x) * eased),
                          (int) (bricks[i].y + (ANIM_H / 2 - bricks[i].y) * eased), size, size, 1);
        lcd_flush();
        anim_sleep_ms(20);
    }
    lcd_clear();
    lcd_flush();
}

/* The bricks fall into place and the bar grows while the menu is loading. Nothing waits for this:
 * when the menu is ready, the bar runs to the end and the picture closes in 0.4 s, and the services
 * are already starting in the meantime. */
static inline void anim_power_on_sequence(void) {
    brick_t bricks[128];
    int count = anim_get_bricks(bricks, 128);
    double t0 = anim_get_time_ms(), last = t0, bar = 0.0;

    while (bar < 1.0 && last - t0 < 15000.0) {
        double now = anim_get_time_ms(), goal = anim_boot_goal();
        /* slower and slower towards the goal, but to the end in 0.15 s */
        if (goal >= 1.0) bar += (now - last) / 150.0;
        else bar += (goal - bar) * (now - last) / (now - last + 700.0);
        if (bar > 1.0) bar = 1.0;
        last = now;

        lcd_clear();
        for (int i = 0; i < count; i++) {
            double p = (now - t0 - bricks[i].delay) / 400.0;
            if (p < 0.0) continue;
            double y = p < 1.0 ? (1.0 - anim_ease_out_bounce(p)) * -70.0 : 0.0;
            anim_draw_brick(bricks[i].x, (int) round(bricks[i].y + y), BW, BH);
        }
        anim_draw_bar(PROG_CX, PROG_CY_BELOW, PROG_W, PROG_H, bar);
        lcd_flush();
        anim_sleep_ms(25);
    }
    anim_collapse(bricks, count, 250.0);
}

static inline void anim_shutdown_sequence(void) {
    lcd_clear();
    lcd_flush();
    anim_sleep_ms(100);

    brick_t bricks[128];
    int count = anim_get_bricks(bricks, 128);

    /* 1) INTRO — bricks expanduji z centra */
    anim_intro_build(bricks, count);
    anim_sleep_ms(200);

    /* 2) Bar se appears full (fill=1) -> drain -> exit */
    anim_bar_entrance(PROG_CX, PROG_CY_BELOW, bricks, count, 1.0);
    anim_sleep_ms(150);
    anim_bar_drain(PROG_CX, PROG_CY_BELOW, bricks, count, 900.0);
    anim_bar_exit(PROG_CX, PROG_CY_BELOW, bricks, count, 0.0);
    anim_sleep_ms(150);

    /* 3) bricks fall down */
    double t0 = anim_get_time_ms();
    while (1) {
        double t = anim_get_time_ms() - t0;
        lcd_clear();
        int alive = 0;
        for (int i = 0; i < count; i++) {
            double delay = (double) bricks[i].li * 80.0 + (double) bricks[i].sIdx * 14.0;
            double el = t - delay;
            if (el < 0) {
                anim_draw_brick(bricks[i].x, bricks[i].y, BW, BH);
                alive = 1;
                continue;
            }
            double prog = el / 550.0;
            if (prog > 1.0) prog = 1.0;
            if (prog < 1.0) alive = 1;
            double yOff = prog * prog * 240.0;
            int curY = bricks[i].y + (int) round(yOff);
            if (curY < ANIM_H + 10) {
                anim_draw_brick(bricks[i].x, curY, BW, BH);
            }
        }
        lcd_flush();
        if (!alive) break;
        anim_sleep_ms(16);
    }
    lcd_clear();
    lcd_flush();
    anim_sleep_ms(300);
}

#endif /* BRICKED_ANIM_H_INCLUDED */
