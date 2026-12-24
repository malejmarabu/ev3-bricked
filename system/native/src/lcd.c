/* lcd.c - draws on /dev/fb0, with 32 bits for a pixel (DRM) or with one (an old fbdev) */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "lcd.h"

#define LCD_ROWB 24

static int fb_fd = -1;
static int fb_broken = 0;
static int fb_bpp = 32;
static size_t fb_line_len = 0;

static uint8_t frame[LCD_ROWB * LCD_H_PX];

/* what is on the display */
static uint8_t shown[sizeof frame];
static int shown_valid = 0;

static uint32_t frame32[LCD_W * LCD_H_PX];

int lcd_open(void) {
    /* the driver may come later than PID 1 */
    for (int retry = 0; retry < 25; retry++) {
        fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
        if (fb_fd >= 0) break;
        usleep(100000);
    }
    if (fb_fd < 0) {
        fprintf(stderr, "lcd: cannot open /dev/fb0: %s\n", strerror(errno));
        return -1;
    }

    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) == 0) {
        fb_bpp = var.bits_per_pixel;
    } else {
        fb_bpp = 32; /* Default modern DRM fallback */
    }

    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) == 0) {
        fb_line_len = fix.line_length;
    } else {
        fb_line_len = (fb_bpp == 32) ? (LCD_W * 4) : LCD_ROWB;
    }

    /* White first, then switch the display on. It takes 0.3 s when it was off. */
    fb_broken = 0;
    shown_valid = 0;
    lcd_clear();
    lcd_flush();
    ioctl(fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);

    return 0;
}

void lcd_close(void) {
    if (fb_fd >= 0) close(fb_fd);
    fb_fd = -1;
}

/* Sends only the rows that changed since the last call. */
void lcd_flush(void) {
    if (fb_fd < 0 || fb_broken) return;

    int first = 0, last = LCD_H_PX - 1;
    if (shown_valid) {
        while (first <= last && !memcmp(&frame[first * LCD_ROWB], &shown[first * LCD_ROWB], LCD_ROWB)) first++;
        while (last > first && !memcmp(&frame[last * LCD_ROWB], &shown[last * LCD_ROWB], LCD_ROWB)) last--;
        if (first > last) return;
    }

    if (fb_bpp != 32) {
        /* Legacy 1bpp write */
        size_t len = (size_t) (last - first + 1) * LCD_ROWB;
        fb_broken = pwrite(fb_fd, &frame[first * LCD_ROWB], len, first * LCD_ROWB) != (ssize_t) len;
    } else {
        /* 1 = ink = black, 0 = background = white */
        for (int y = first; y <= last; y++) {
            const uint8_t *row_src = &frame[y * LCD_ROWB];
            uint32_t *row_dst = &frame32[y * LCD_W];
            for (int x = 0; x < LCD_W; x++)
                row_dst[x] = (row_src[x >> 3] >> (x & 7)) & 1 ? 0x00000000U : 0x00FFFFFFU;
        }
        /* write() starts the transfer to the display at once */
        if (fb_line_len == LCD_W * 4) {
            size_t len = (size_t) (last - first + 1) * LCD_W * 4;
            fb_broken = pwrite(fb_fd, &frame32[first * LCD_W], len, first * LCD_W * 4) != (ssize_t) len;
        } else {
            for (int y = first; y <= last && !fb_broken; y++)
                fb_broken = pwrite(fb_fd, &frame32[y * LCD_W], LCD_W * 4, y * (off_t) fb_line_len) != LCD_W * 4;
        }
    }
    memcpy(shown, frame, sizeof shown);
    shown_valid = 1;
}

void lcd_clear(void) {
    memset(frame, 0, sizeof frame);
}

void lcd_set_px(int x, int y, int on) {
    if (x < 0 || y < 0 || x >= LCD_W || y >= LCD_H_PX) return;
    uint8_t *b = &frame[y * LCD_ROWB + (x >> 3)];
    uint8_t m = (uint8_t)(1u << (x & 7));
    if (on) *b |= m;
    else *b &= (uint8_t) ~m;
}

void lcd_fill_rect(int x, int y, int w, int h, int on) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            lcd_set_px(xx, yy, on);
}
