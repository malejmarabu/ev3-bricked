#include "Canvas.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace ev3menu {

namespace {

struct Glyph7 {
    std::array<uint8_t, 7> rows{};
};

constexpr Glyph7 pack_font5x7(std::array<uint8_t, 5> cols) noexcept {
    Glyph7 g{};
    for (int r = 0; r < 7; ++r) {
        uint8_t mask = 0;
        for (int c = 0; c < 5; ++c) {
            if (cols[c] & (1U << r)) {
                mask |= static_cast<uint8_t>(1U << c);
            }
        }
        g.rows[r] = mask;
    }
    return g;
}

constexpr Glyph7 pack_icon7(std::array<std::string_view, 7> pattern) noexcept {
    Glyph7 g{};
    for (int r = 0; r < 7; ++r) {
        uint8_t mask = 0;
        for (int c = 0; c < 7; ++c) {
            if (pattern[r][c] == '#') {
                mask |= static_cast<uint8_t>(1U << c);
            }
        }
        g.rows[r] = mask;
    }
    return g;
}

// 5x7 ASCII font (codes 32..126) transposed at compile time into row bitmasks (LSB left).
constexpr std::array<Glyph7, 95> FONT5X7_ASCII = {
    pack_font5x7({0, 0, 0, 0, 0}),       // 32 ' '
    pack_font5x7({0, 0, 95, 0, 0}),      // 33 '!'
    pack_font5x7({0, 7, 0, 7, 0}),       // 34 '"'
    pack_font5x7({20, 127, 20, 127, 20}),// 35 '#'
    pack_font5x7({36, 42, 127, 42, 18}), // 36 '$'
    pack_font5x7({35, 19, 8, 100, 98}),  // 37 '%'
    pack_font5x7({54, 73, 85, 34, 80}),  // 38 '&'
    pack_font5x7({0, 5, 3, 0, 0}),       // 39 '\''
    pack_font5x7({0, 28, 34, 65, 0}),    // 40 '('
    pack_font5x7({0, 65, 34, 28, 0}),    // 41 ')'
    pack_font5x7({20, 8, 62, 8, 20}),    // 42 '*'
    pack_font5x7({8, 8, 62, 8, 8}),      // 43 '+'
    pack_font5x7({0, 80, 48, 0, 0}),     // 44 ','
    pack_font5x7({8, 8, 8, 8, 8}),       // 45 '-'
    pack_font5x7({0, 96, 96, 0, 0}),     // 46 '.'
    pack_font5x7({32, 16, 8, 4, 2}),     // 47 '/'
    pack_font5x7({62, 81, 73, 69, 62}),  // 48 '0'
    pack_font5x7({0, 66, 127, 64, 0}),   // 49 '1'
    pack_font5x7({66, 97, 81, 73, 70}),  // 50 '2'
    pack_font5x7({33, 65, 69, 75, 49}),  // 51 '3'
    pack_font5x7({24, 20, 18, 127, 16}), // 52 '4'
    pack_font5x7({39, 69, 69, 69, 57}),  // 53 '5'
    pack_font5x7({60, 74, 73, 73, 48}),  // 54 '6'
    pack_font5x7({1, 113, 9, 5, 3}),     // 55 '7'
    pack_font5x7({54, 73, 73, 73, 54}),  // 56 '8'
    pack_font5x7({6, 73, 73, 41, 30}),   // 57 '9'
    pack_font5x7({0, 54, 54, 0, 0}),     // 58 ':'
    pack_font5x7({0, 86, 54, 0, 0}),     // 59 ';'
    pack_font5x7({8, 20, 34, 65, 0}),    // 60 '<'
    pack_font5x7({20, 20, 20, 20, 20}),  // 61 '='
    pack_font5x7({0, 65, 34, 20, 8}),    // 62 '>'
    pack_font5x7({2, 1, 81, 9, 6}),      // 63 '?'
    pack_font5x7({50, 73, 121, 65, 62}), // 64 '@'
    pack_font5x7({126, 17, 17, 17, 126}),// 65 'A'
    pack_font5x7({127, 73, 73, 73, 54}), // 66 'B'
    pack_font5x7({62, 65, 65, 65, 34}),  // 67 'C'
    pack_font5x7({127, 65, 65, 34, 28}), // 68 'D'
    pack_font5x7({127, 73, 73, 73, 65}), // 69 'E'
    pack_font5x7({127, 9, 9, 9, 1}),     // 70 'F'
    pack_font5x7({62, 65, 73, 73, 122}), // 71 'G'
    pack_font5x7({127, 8, 8, 8, 127}),   // 72 'H'
    pack_font5x7({0, 65, 127, 65, 0}),   // 73 'I'
    pack_font5x7({32, 64, 65, 63, 1}),   // 74 'J'
    pack_font5x7({127, 8, 20, 34, 65}),  // 75 'K'
    pack_font5x7({127, 64, 64, 64, 64}), // 76 'L'
    pack_font5x7({127, 2, 12, 2, 127}),  // 77 'M'
    pack_font5x7({127, 4, 8, 16, 127}),  // 78 'N'
    pack_font5x7({62, 65, 65, 65, 62}),  // 79 'O'
    pack_font5x7({127, 9, 9, 9, 6}),     // 80 'P'
    pack_font5x7({62, 65, 81, 33, 94}),  // 81 'Q'
    pack_font5x7({127, 9, 25, 41, 70}),  // 82 'R'
    pack_font5x7({70, 73, 73, 73, 49}),  // 83 'S'
    pack_font5x7({1, 1, 127, 1, 1}),     // 84 'T'
    pack_font5x7({63, 64, 64, 64, 63}),  // 85 'U'
    pack_font5x7({31, 32, 64, 32, 31}),  // 86 'V'
    pack_font5x7({63, 64, 56, 64, 63}),  // 87 'W'
    pack_font5x7({99, 20, 8, 20, 99}),   // 88 'X'
    pack_font5x7({7, 8, 112, 8, 7}),     // 89 'Y'
    pack_font5x7({97, 81, 73, 69, 67}),  // 90 'Z'
    pack_font5x7({0, 127, 65, 65, 0}),   // 91 '['
    pack_font5x7({2, 4, 8, 16, 32}),     // 92 '\\'
    pack_font5x7({0, 65, 65, 127, 0}),   // 93 ']'
    pack_font5x7({4, 2, 1, 2, 4}),       // 94 '^'
    pack_font5x7({64, 64, 64, 64, 64}),  // 95 '_'
    pack_font5x7({0, 1, 2, 4, 0}),       // 96 '`'
    pack_font5x7({32, 84, 84, 84, 120}), // 97 'a'
    pack_font5x7({127, 72, 68, 68, 56}), // 98 'b'
    pack_font5x7({56, 68, 68, 68, 32}),  // 99 'c'
    pack_font5x7({56, 68, 68, 72, 127}), // 100 'd'
    pack_font5x7({56, 84, 84, 84, 24}),  // 101 'e'
    pack_font5x7({8, 126, 9, 1, 2}),     // 102 'f'
    pack_font5x7({12, 82, 82, 82, 62}),  // 103 'g'
    pack_font5x7({127, 8, 4, 4, 120}),   // 104 'h'
    pack_font5x7({0, 68, 125, 64, 0}),   // 105 'i'
    pack_font5x7({32, 64, 68, 61, 0}),   // 106 'j'
    pack_font5x7({127, 16, 40, 68, 0}),  // 107 'k'
    pack_font5x7({0, 65, 127, 64, 0}),   // 108 'l'
    pack_font5x7({124, 4, 24, 4, 120}),  // 109 'm'
    pack_font5x7({124, 8, 4, 4, 120}),   // 110 'n'
    pack_font5x7({56, 68, 68, 68, 56}),  // 111 'o'
    pack_font5x7({124, 20, 20, 20, 8}),  // 112 'p'
    pack_font5x7({8, 20, 20, 24, 124}),  // 113 'q'
    pack_font5x7({124, 8, 4, 4, 8}),     // 114 'r'
    pack_font5x7({72, 84, 84, 84, 32}),  // 115 's'
    pack_font5x7({4, 63, 68, 64, 32}),   // 116 't'
    pack_font5x7({60, 64, 64, 32, 124}), // 117 'u'
    pack_font5x7({28, 32, 64, 32, 28}),  // 118 'v'
    pack_font5x7({60, 64, 48, 64, 60}),  // 119 'w'
    pack_font5x7({68, 40, 16, 40, 68}),  // 120 'x'
    pack_font5x7({12, 80, 80, 80, 60}),  // 121 'y'
    pack_font5x7({68, 100, 84, 76, 68}), // 122 'z'
    pack_font5x7({0, 8, 54, 65, 0}),     // 123 '{'
    pack_font5x7({0, 0, 127, 0, 0}),     // 124 '|'
    pack_font5x7({0, 65, 54, 8, 0}),     // 125 '}'
    pack_font5x7({8, 4, 8, 16, 8})       // 126 '~'
};

// Special Unicode 5x7 glyphs from v7 spec
constexpr Glyph7 GLYPH_DEGREE   = pack_font5x7({2, 5, 2, 0, 0});      // U+00B0 °
constexpr Glyph7 GLYPH_MIDDOT   = pack_font5x7({0, 24, 24, 0, 0});    // U+00B7 ·
constexpr Glyph7 GLYPH_SUP2     = pack_font5x7({10, 13, 11, 0, 0});   // U+00B2 ²
constexpr Glyph7 GLYPH_EMDASH   = pack_font5x7({8, 8, 8, 8, 8});      // U+2014 —
constexpr Glyph7 GLYPH_ELLIPSIS = pack_font5x7({64, 0, 64, 0, 64});   // U+2026 …
constexpr Glyph7 GLYPH_LGUIL    = pack_font5x7({8, 20, 34, 0, 0});    // U+2039 ‹
constexpr Glyph7 GLYPH_RGUIL    = pack_font5x7({0, 34, 20, 8, 0});    // U+203A ›
constexpr Glyph7 GLYPH_PLAY     = pack_font5x7({127, 62, 28, 8, 0});  // U+25B6 ▶
constexpr Glyph7 GLYPH_CHECK    = pack_font5x7({16, 32, 64, 48, 12}); // U+2713 ✓

struct IconEntry {
    std::string_view name;
    Glyph7 glyph;
};

// Complete 7x7 hardware icon set from v7 spec
constexpr std::array<IconEntry, 23> ICONS7 = {{
    {"wifi",   pack_icon7({"..###..", ".#...#.", "#.....#", ".#.#.#.", "...#...", "...#...", "......."})},
    {"bt",     pack_icon7({"...#...", ".#.##..", "..###..", "...#...", "..###..", ".#.##..", "...#..."})},
    {"usb",    pack_icon7({"...#...", "..###..", "...#...", ".#.#.#.", ".#.#.#.", "...#...", "..###.."})},
    {"lock",   pack_icon7({"..###..", ".#...#.", ".#...#.", "#######", "###.###", "###.###", "#######"})},
    {"folder", pack_icon7({".###...", "#...###", "#######", "#.....#", "#.....#", "#.....#", "#######"})},
    {"file",   pack_icon7({".####..", ".#..##.", ".#####.", ".#...#.", ".#...#.", ".#...#.", ".#####."})},
    {"exec",   pack_icon7({".#.....", ".###...", ".#####.", ".######", ".#####.", ".###...", ".#....."})},
    {"chip",   pack_icon7({".#.#.#.", ".#####.", "##...##", ".#.#.#.", "##...##", ".#####.", ".#.#.#."})},
    {"proc",   pack_icon7({"##.##..", "##.##..", ".......", "##.##..", "##.##..", ".......", "##.##.."})},
    {"gear",   pack_icon7({"..#.#..", ".#####.", "##...##", ".#.#.#.", "##...##", ".#####.", "..#.#.."})},
    {"power",  pack_icon7({"...#...", ".#.#.#.", "#..#..#", "#..#..#", "#.....#", ".#...#.", "..###.."})},
    {"reboot", pack_icon7({"..###..", ".#...#.", "#.....#", "#...###", "#....#.", ".#.....", "..###.."})},
    {"close",  pack_icon7({"#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#"})},
    {"shift",  pack_icon7({"...#...", "..###..", ".#####.", "#######", "..###..", "..###..", "..###.."})},
    {"sound",  pack_icon7({"....#..", "...##..", ".####.#", "#####.#", ".####.#", "...##..", "....#.."})},
    {"info",   pack_icon7({"..###..", ".#...#.", "#..#..#", "#..#..#", "#.....#", ".#...#.", "..###.."})},
    {"link",   pack_icon7({"..###..", ".#...#.", ".#.#.#.", "...#...", ".#.#.#.", ".#...#.", "..###.."})},
    {"batt",   pack_icon7({".#####.", "#.....#", "#.###.#", "#.###.#", "#.###.#", "#.....#", "#######"})},
    {"edit",   pack_icon7({".....#.", "....###", "...###.", "..###..", ".###...", "###....", "##....."})},
    {"screen", pack_icon7({"#######", "#.....#", "#.....#", "#.....#", "#######", "..#....", ".###..."})},
    {"disk",   pack_icon7({".#####.", "#.....#", "#.##..#", "#.##..#", "#.###.#", "#.....#", "#######"})},
    {"scan",   pack_icon7({"...#...", "..###..", ".##.##.", "##...##", ".##.##.", "..###..", "...#..."})},
    {"led",    pack_icon7({"..###..", ".#.#.#.", ".#####.", ".#####.", "..###..", "..###..", "...#..."})}
}};

uint32_t next_codepoint(std::string_view str, size_t& idx) noexcept {
    const uint8_t b0 = static_cast<uint8_t>(str[idx++]);
    if (b0 < 0x80U) return b0;

    if ((b0 & 0xE0U) == 0xC0U && idx < str.size()) {
        const uint8_t b1 = static_cast<uint8_t>(str[idx]);
        if ((b1 & 0xC0U) == 0x80U) {
            ++idx;
            return (static_cast<uint32_t>(b0 & 0x1FU) << 6) | (b1 & 0x3FU);
        }
    } else if ((b0 & 0xF0U) == 0xE0U && idx + 1 < str.size()) {
        const uint8_t b1 = static_cast<uint8_t>(str[idx]);
        const uint8_t b2 = static_cast<uint8_t>(str[idx + 1]);
        if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U) {
            idx += 2;
            return (static_cast<uint32_t>(b0 & 0x0FU) << 12) |
                   (static_cast<uint32_t>(b1 & 0x3FU) << 6) |
                   (b2 & 0x3FU);
        }
    } else if ((b0 & 0xF8U) == 0xF0U && idx + 2 < str.size()) {
        const uint8_t b1 = static_cast<uint8_t>(str[idx]);
        const uint8_t b2 = static_cast<uint8_t>(str[idx + 1]);
        const uint8_t b3 = static_cast<uint8_t>(str[idx + 2]);
        if ((b1 & 0xC0U) == 0x80U && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U) {
            idx += 3;
            return (static_cast<uint32_t>(b0 & 0x07U) << 18) |
                   (static_cast<uint32_t>(b1 & 0x3FU) << 12) |
                   (static_cast<uint32_t>(b2 & 0x3FU) << 6) |
                   (b3 & 0x3FU);
        }
    }
    return '?';
}

const Glyph7& lookup_font_glyph(uint32_t cp) noexcept {
    if (cp >= 32U && cp <= 126U) {
        return FONT5X7_ASCII[cp - 32U];
    }
    switch (cp) {
        case 0x00B0U: return GLYPH_DEGREE;
        case 0x00B2U: return GLYPH_SUP2;
        case 0x00B7U: return GLYPH_MIDDOT;
        case 0x2014U: return GLYPH_EMDASH;
        case 0x2026U: return GLYPH_ELLIPSIS;
        case 0x2039U: return GLYPH_LGUIL;
        case 0x203AU: return GLYPH_RGUIL;
        case 0x25B6U: return GLYPH_PLAY;
        case 0x2713U: return GLYPH_CHECK;
        default:      return FONT5X7_ASCII['?' - 32];
    }
}

template <typename ByteMaskOp, typename ByteFillOp>
bool for_each_rect_byte(uint8_t* buf, int x, int y, int w, int h,
                        ByteMaskOp&& apply_mask, ByteFillOp&& apply_full) noexcept {
    if (w <= 0 || h <= 0 || x >= LCD_WIDTH || y >= LCD_HEIGHT) return false;
    const int x0 = std::max(0, x);
    const int y0 = std::max(0, y);
    const int x1 = static_cast<int>(std::min<int64_t>(LCD_WIDTH, static_cast<int64_t>(x) + w));
    const int y1 = static_cast<int>(std::min<int64_t>(LCD_HEIGHT, static_cast<int64_t>(y) + h));
    if (x0 >= x1 || y0 >= y1) return false;

    const int end_x = x1 - 1;
    const int b0 = x0 >> 3;
    const int b1 = end_x >> 3;
    const uint8_t left_mask = static_cast<uint8_t>(0xFFU << (x0 & 7));
    const uint8_t right_mask = static_cast<uint8_t>(0xFFU >> (7 - (end_x & 7)));

    if (b0 == b1) {
        const uint8_t mask = static_cast<uint8_t>(left_mask & right_mask);
        uint8_t* p = buf + y0 * LCD_STRIDE + b0;
        for (int r = y0; r < y1; ++r, p += LCD_STRIDE) {
            apply_mask(*p, mask);
        }
    } else {
        const int mid = b1 - b0 - 1;
        uint8_t* row = buf + y0 * LCD_STRIDE;
        for (int r = y0; r < y1; ++r, row += LCD_STRIDE) {
            apply_mask(row[b0], left_mask);
            if (mid > 0) apply_full(row + b0 + 1, mid);
            apply_mask(row[b1], right_mask);
        }
    }
    return true;
}

} // namespace

void Canvas::invert() noexcept {
    for (uint8_t& b : buffer_) {
        b ^= 0xFFU;
    }
    dirty_ = true;
}

void Canvas::rect(int x, int y, int w, int h, bool c) noexcept {
    bool modified = false;
    if (c ^ inverted_) {
        modified = for_each_rect_byte(
            buffer_.data(), x, y, w, h,
            [](uint8_t& dst, uint8_t mask) noexcept { dst |= mask; },
            [](uint8_t* dst, int count) noexcept { std::memset(dst, 0xFF, count); });
    } else {
        modified = for_each_rect_byte(
            buffer_.data(), x, y, w, h,
            [](uint8_t& dst, uint8_t mask) noexcept { dst &= static_cast<uint8_t>(~mask); },
            [](uint8_t* dst, int count) noexcept { std::memset(dst, 0x00, count); });
    }
    if (modified) dirty_ = true;
}

void Canvas::vline(int x, int y, int h, bool c) noexcept {
    if (h <= 0 || x < 0 || x >= LCD_WIDTH) return;
    const int y0 = std::max(0, y);
    const int y1 = (h > LCD_HEIGHT - y) ? LCD_HEIGHT : (y + h);
    if (y0 >= y1) return;

    const uint8_t mask = static_cast<uint8_t>(1U << (x & 7));
    uint8_t* p = buffer_.data() + y0 * LCD_STRIDE + (x >> 3);
    if (c ^ inverted_) {
        for (int r = y0; r < y1; ++r, p += LCD_STRIDE) *p |= mask;
    } else {
        const uint8_t inv_mask = static_cast<uint8_t>(~mask);
        for (int r = y0; r < y1; ++r, p += LCD_STRIDE) *p &= inv_mask;
    }
    dirty_ = true;
}

void Canvas::frame(int x, int y, int w, int h) noexcept {
    rect(x, y, w, h, false);
    round_rect(x, y, w, h, 2, true);
    round_rect(x + 2, y + 2, w - 4, h - 4, 1, true);
}

void Canvas::frame_scrollbar(int x, int y, int w, int h, int pad, int top, int shown, int count) noexcept {
    if (count <= shown) return;
    const int middle = x + w / 2, track_x = x + w - 7, track_y = y + pad, track_h = h - pad * 2;
    for (int dy = 0; dy < 4; ++dy) {
        if (top > 0) rect(middle - dy, y + 4 + dy, 1 + 2 * dy, 1, true);
        if (top + shown < count) rect(middle - dy, y + h - 5 - dy, 1 + 2 * dy, 1, true);
    }
    for (int dot = track_y; dot < track_y + track_h; dot += 2) px(track_x + 1, dot, true);
    const int thumb_h = std::max(6, track_h * shown / count);
    fill_round_rect(track_x, track_y + (track_h - thumb_h) * top / (count - shown), 3, thumb_h, 1, true);
}

void Canvas::stroke_rect(int x, int y, int w, int h, bool c) noexcept {
    if (w <= 0 || h <= 0) return;
    if (h == 1) {
        rect(x, y, w, 1, c);
        return;
    }
    if (w == 1) {
        vline(x, y, h, c);
        return;
    }
    rect(x, y, w, 1, c);
    rect(x, y + h - 1, w, 1, c);
    vline(x, y + 1, h - 2, c);
    vline(x + w - 1, y + 1, h - 2, c);
}

void Canvas::round_rect(int x, int y, int w, int h, int r, bool c) noexcept {
    if (w <= 0 || h <= 0) return;
    if (r <= 0 || w < 4 || h < 4) {
        stroke_rect(x, y, w, h, c);
        return;
    }
    if (2 * r > w) r = w / 2;
    if (2 * r > h) r = h / 2;

    rect(x + r, y, w - 2 * r, 1, c);
    rect(x + r, y + h - 1, w - 2 * r, 1, c);
    vline(x, y + r, h - 2 * r, c);
    vline(x + w - 1, y + r, h - 2 * r, c);
    if (r >= 2) {
        px(x + 1, y + 1, c);
        px(x + w - 2, y + 1, c);
        px(x + 1, y + h - 2, c);
        px(x + w - 2, y + h - 2, c);
    }
}

void Canvas::fill_round_rect(int x, int y, int w, int h, int r, bool c) noexcept {
    if (w <= 0 || h <= 0) return;
    if (r <= 0) {
        rect(x, y, w, h, c);
        return;
    }
    for (int dy = 0; dy < h; ++dy) {
        int inset = 0;
        if (dy < r) inset = std::max(inset, r - dy);
        if (dy >= h - r) inset = std::max(inset, r - (h - 1 - dy));
        const int span_w = w - 2 * inset;
        if (span_w > 0) {
            rect(x + inset, y + dy, span_w, 1, c);
        }
    }
}

void Canvas::blit_glyph(int x, int y, int w, const uint8_t* rows, bool c) noexcept {
    if (x + w <= 0 || x >= LCD_WIDTH || y + 7 <= 0 || y >= LCD_HEIGHT) return;

    const bool draw_bit = c ^ inverted_;
    if (x >= 0 && x + w <= LCD_WIDTH && y >= 0 && y + 7 <= LCD_HEIGHT) {
        const int bit_off = x & 7;
        uint8_t* dst = buffer_.data() + y * LCD_STRIDE + (x >> 3);
        if (draw_bit) {
            for (int r = 0; r < 7; ++r, dst += LCD_STRIDE) {
                const uint16_t shifted = static_cast<uint16_t>(rows[r]) << bit_off;
                const uint8_t lo = static_cast<uint8_t>(shifted & 0xFFU);
                const uint8_t hi = static_cast<uint8_t>(shifted >> 8);
                if (lo) dst[0] |= lo;
                if (hi) dst[1] |= hi;
            }
        } else {
            for (int r = 0; r < 7; ++r, dst += LCD_STRIDE) {
                const uint16_t shifted = static_cast<uint16_t>(rows[r]) << bit_off;
                const uint8_t lo = static_cast<uint8_t>(shifted & 0xFFU);
                const uint8_t hi = static_cast<uint8_t>(shifted >> 8);
                if (lo) dst[0] &= static_cast<uint8_t>(~lo);
                if (hi) dst[1] &= static_cast<uint8_t>(~hi);
            }
        }
        dirty_ = true;
        return;
    }

    const int r_start = std::max(0, -y);
    const int r_end = std::min(7, LCD_HEIGHT - y);
    const int c_start = std::max(0, -x);
    const int c_end = std::min(w, LCD_WIDTH - x);
    for (int r = r_start; r < r_end; ++r) {
        const uint8_t row_bits = rows[r];
        uint8_t* row_ptr = buffer_.data() + (y + r) * LCD_STRIDE;
        for (int col = c_start; col < c_end; ++col) {
            if (row_bits & (1U << col)) {
                const int px_x = x + col;
                const uint8_t mask = static_cast<uint8_t>(1U << (px_x & 7));
                if (draw_bit) {
                    row_ptr[px_x >> 3] |= mask;
                } else {
                    row_ptr[px_x >> 3] &= static_cast<uint8_t>(~mask);
                }
            }
        }
    }
    dirty_ = true;
}

int Canvas::measure_text(std::string_view str) const noexcept {
    int count = 0;
    size_t idx = 0;
    while (idx < str.size()) {
        (void)next_codepoint(str, idx);
        ++count;
    }
    return count == 0 ? 0 : (count * 6 - 1);
}

void Canvas::text(std::string_view str, int x, int y, bool c, int max_w) noexcept {
    int cx = x;
    size_t idx = 0;
    while (idx < str.size()) {
        if (cx + 5 > x + max_w) {
            if (cx + 5 <= x + max_w + 1 && cx < LCD_WIDTH) {
                blit_glyph(cx, y, 5, GLYPH_ELLIPSIS.rows.data(), c);
            } else if (cx + 1 <= x + max_w) {
                px(cx, y + 6, c);
            }
            break;
        }
        const uint32_t cp = next_codepoint(str, idx);
        if (cx < LCD_WIDTH) {
            const Glyph7& glyph = lookup_font_glyph(cp);
            blit_glyph(cx, y, 5, glyph.rows.data(), c);
        }
        cx += 6;
    }
}

void Canvas::icon7(std::string_view name, int x, int y, bool c) noexcept {
    for (const auto& entry : ICONS7) {
        if (entry.name == name) {
            blit_glyph(x, y, 7, entry.glyph.rows.data(), c);
            return;
        }
    }
}

} // namespace ev3menu
