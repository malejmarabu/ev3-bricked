#include "ev3/display.hpp"
#include "font8x8.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace ev3 {

namespace {

constexpr int kWidth = Display::Width, kHeight = Display::Height, kStride = Display::Stride;
constexpr uint32_t kWhite = 0x00FFFFFF;

// Black pixels are 1, the lowest bit is left.
uint8_t g_picture[kHeight * kStride];

struct Screen {
    uint32_t* pixels{nullptr};
    size_t line{0}; // pixels
};

// The driver has only the format with 32 bits for a pixel.
const Screen& screen() {
    static const Screen s = [] {
        Screen out;
        const int fd = ::open("/dev/fb0", O_RDWR | O_CLOEXEC);
        fb_var_screeninfo var{};
        fb_fix_screeninfo fix{};
        if (fd >= 0 && (::ioctl(fd, FBIOGET_VSCREENINFO, &var) != 0 || ::ioctl(fd, FBIOGET_FSCREENINFO, &fix) != 0)) {
            var.xres = kWidth; // the tests have a file instead of the display
            var.yres = kHeight;
            var.bits_per_pixel = 32;
            fix.line_length = kWidth * 4;
        }
        if (fd >= 0 && var.bits_per_pixel == 32 && var.xres >= kWidth && var.yres >= kHeight) {
            void* p = ::mmap(nullptr, fix.line_length * var.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (p != MAP_FAILED) out = {static_cast<uint32_t*>(p), fix.line_length / 4};
        }
        // During the start the display is on and belongs to the animation until it ends.
        if (out.pixels && ::access("/var/run/boot_anim.lock", F_OK) != 0) {
            std::fill_n(out.pixels, out.line * kHeight, kWhite); // first, so it does not flash black
            ::ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
        }
        if (fd >= 0) ::close(fd);
        return out;
    }();
    return s;
}

void set(uint8_t& byte, unsigned mask, bool black) {
    byte = static_cast<uint8_t>(black ? byte | mask : byte & ~mask);
}

// Eight pixels from x to the right. Only those in the mask are changed.
void put8(int x, int y, unsigned bits, unsigned mask) {
    if (y < 0 || y >= kHeight || x <= -8 || x >= kWidth) return;
    if (x < 0) {
        bits >>= -x;
        mask >>= -x;
        x = 0;
    }
    uint8_t* row = g_picture + y * kStride + x / 8;
    bits <<= x % 8;
    mask <<= x % 8;
    row[0] = static_cast<uint8_t>((row[0] & ~mask) | (bits & mask));
    if (mask > 0xFF && x / 8 + 1 < kStride) row[1] = static_cast<uint8_t>((row[1] & ~(mask >> 8)) | ((bits & mask) >> 8));
}

// Row from x0 to x1, both included
void span(int64_t x0, int64_t x1, int64_t y, bool black) {
    if (y < 0 || y >= kHeight || x0 > x1 || x0 >= kWidth || x1 < 0) return;
    const int a = static_cast<int>(std::max<int64_t>(x0, 0)), b = static_cast<int>(std::min<int64_t>(x1, kWidth - 1));
    uint8_t* row = g_picture + y * kStride;
    const unsigned first = 0xFFu << (a % 8) & 0xFF, last = 0xFFu >> (7 - b % 8);
    if (a / 8 == b / 8) return set(row[a / 8], first & last, black);
    set(row[a / 8], first, black);
    std::memset(row + a / 8 + 1, black ? 0xFF : 0, static_cast<size_t>(b / 8 - a / 8 - 1));
    set(row[b / 8], last, black);
}

// Next character of a text in UTF-8, letters with accents without them
char next_char(std::string_view text, size_t& at) {
    const auto c = static_cast<unsigned char>(text[at++]);
    if (c < 0x80) return static_cast<char>(c);
    unsigned code = c & 0x1F;
    bool two = c >= 0xC0 && c < 0xE0;
    while (at < text.size() && (text[at] & 0xC0) == 0x80) code = code << 6 | (text[at++] & 0x3F);
    if (two && code >= 0xC0 && code < 0xC0 + sizeof(kWithoutAccent) - 1) return kWithoutAccent[code - 0xC0];
    return two && code == 0xB0 ? '\x7F' : '?'; // the sign of degrees
}

} // namespace

bool Display::is_available() { return screen().pixels != nullptr; }

void Display::show(const uint8_t* picture, int first, int last) {
    const Screen& s = screen();
    if (!s.pixels || !picture) return;
    for (int y = std::max(first, 0); y <= std::min(last, kHeight - 1); ++y) {
        const uint8_t* from = picture + y * kStride;
        uint32_t* to = s.pixels + static_cast<size_t>(y) * s.line;
        for (int x = 0; x < kWidth; x += 8) {
            unsigned bits = *from++;
            for (uint32_t *p = to + x, *end = to + std::min(x + 8, kWidth); p < end; bits >>= 1)
                *p++ = ((bits & 1) - 1) & kWhite;
        }
    }
}

void Display::clear() { std::memset(g_picture, 0, sizeof(g_picture)); }
void Display::update() { show(g_picture); }
void Display::pixel(int x, int y, bool black) { span(x, x, y, black); }

void Display::text(int x, int y, std::string_view text, bool invert) {
    const int start = x;
    for (size_t at = 0; at < text.size() && y < kHeight;) {
        const char c = next_char(text, at);
        if (c == '\n') {
            x = start;
            y += 8;
            continue;
        }
        const uint8_t* glyph = kFont8x8[c >= 0x20 ? c - 0x20 : '?' - 0x20];
        for (int row = 0; row < 8 && x < kWidth; ++row) put8(x, y + row, invert ? ~glyph[row] & 0xFFu : glyph[row], 0xFF);
        if (x < kWidth) x += 8;
    }
}

void Display::line(int x0, int y0, int x1, int y1, bool black) {
    if (y0 == y1) return span(std::min(x0, x1), std::max(x0, x1), y0, black);
    // Only the part with rows on the screen; the columns are checked for each row.
    const double dx = static_cast<double>(x1) - x0, dy = static_cast<double>(y1) - y0;
    if (std::abs(dx) <= std::abs(dy)) {
        const int from = std::max(std::min(y0, y1), 0), to = std::min(std::max(y0, y1), kHeight - 1);
        for (int y = from; y <= to; ++y) {
            const auto x = static_cast<int64_t>(std::floor(x0 + dx * (static_cast<double>(y) - y0) / dy + 0.5));
            span(x, x, y, black);
        }
    } else {
        const int from = std::max(std::min(x0, x1), 0), to = std::min(std::max(x0, x1), kWidth - 1);
        for (int x = from; x <= to; ++x)
            span(x, x, static_cast<int64_t>(std::floor(y0 + dy * (static_cast<double>(x) - x0) / dx + 0.5)), black);
    }
}

void Display::rect(int x, int y, int width, int height, bool fill, bool black) {
    if (width <= 0 || height <= 0) return;
    const int64_t right = static_cast<int64_t>(x) + width - 1, bottom = static_cast<int64_t>(y) + height - 1;
    for (int64_t row = std::max(y, 0); row <= std::min<int64_t>(bottom, kHeight - 1); ++row) {
        if (fill || row == y || row == bottom) span(x, right, row, black);
        else {
            span(x, x, row, black);
            span(right, right, row, black);
        }
    }
}

void Display::circle(int x, int y, int radius, bool fill, bool black) {
    if (radius < 0 || radius > 10000) return;
    // The eighth part of the circle, the others are its mirror pictures
    for (int dx = 0, dy = radius, error = 1 - radius; dx <= dy; ++dx) {
        const int64_t cx = x, cy = y;
        for (const int sign : {-1, 1}) {
            if (fill) {
                span(cx - dx, cx + dx, cy + sign * dy, black);
                span(cx - dy, cx + dy, cy + sign * dx, black);
                continue;
            }
            for (const int side : {-1, 1}) {
                span(cx + side * dx, cx + side * dx, cy + sign * dy, black);
                span(cx + side * dy, cx + side * dy, cy + sign * dx, black);
            }
        }
        if (error < 0) error += 2 * dx + 3;
        else error += 2 * (dx - dy--) + 5;
    }
}

void Display::bitmap(int x, int y, int width, int height, const uint8_t* data) {
    if (!data || width <= 0 || height <= 0) return;
    const size_t stride = (static_cast<size_t>(width) + 7) / 8;
    for (int64_t row = std::max<int64_t>(0, -static_cast<int64_t>(y)); row < height && y + row < kHeight; ++row)
        for (int64_t column = 0; column < width && x + column < kWidth; column += 8) {
            if (x + column <= -8) continue;
            const unsigned mask = width - column < 8 ? (1u << (width - column)) - 1 : 0xFF;
            put8(static_cast<int>(x + column), static_cast<int>(y + row),
                 data[static_cast<size_t>(row) * stride + static_cast<size_t>(column / 8)], mask);
        }
}

} // namespace ev3
