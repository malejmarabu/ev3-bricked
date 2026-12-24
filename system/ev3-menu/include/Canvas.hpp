#ifndef EV3_MENU_CANVAS_HPP
#define EV3_MENU_CANVAS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ev3menu {

constexpr int LCD_WIDTH = 178;
constexpr int LCD_HEIGHT = 128;
constexpr int LCD_STRIDE = 24; // 24 bytes per line * 128 = 3072 bytes (32-bit aligned 1-bit)
constexpr size_t LCD_BUFFER_SIZE = static_cast<size_t>(LCD_STRIDE) * LCD_HEIGHT;

class Canvas {
public:
    Canvas() noexcept { clear(); }

    void clear() noexcept {
        buffer_.fill(inverted_ ? 0xFFU : 0x00U);
        dirty_ = true;
    }

    bool is_dirty() const noexcept { return dirty_; }
    void clear_dirty() noexcept { dirty_ = false; }
    void mark_dirty() noexcept { dirty_ = true; }

    bool is_inverted() const noexcept { return inverted_; }
    void set_inverted(bool inv) noexcept {
        if (inv != inverted_) {
            inverted_ = inv;
            invert();
        }
    }

    void invert() noexcept;
    // An empty window, and the scrollbar of a list in it
    void frame(int x, int y, int w, int h) noexcept;
    void frame_scrollbar(int x, int y, int w, int h, int pad, int top, int shown, int count) noexcept;

    const uint8_t* buffer() const noexcept { return buffer_.data(); }
    uint8_t* buffer() noexcept { return buffer_.data(); }
    static constexpr size_t buffer_size() noexcept { return LCD_BUFFER_SIZE; }

    void px(int x, int y, bool c = true) noexcept {
        if (x < 0 || x >= LCD_WIDTH || y < 0 || y >= LCD_HEIGHT) return;
        const int byte_idx = y * LCD_STRIDE + (x >> 3);
        const uint8_t bit_mask = static_cast<uint8_t>(1U << (x & 7));
        if (c ^ inverted_) {
            buffer_[byte_idx] |= bit_mask;
        } else {
            buffer_[byte_idx] &= static_cast<uint8_t>(~bit_mask);
        }
        dirty_ = true;
    }

    bool get_px(int x, int y) const noexcept {
        if (x < 0 || x >= LCD_WIDTH || y < 0 || y >= LCD_HEIGHT) return false;
        const int byte_idx = y * LCD_STRIDE + (x >> 3);
        const bool raw = (buffer_[byte_idx] & (1U << (x & 7))) != 0;
        return raw ^ inverted_;
    }

    void rect(int x, int y, int w, int h, bool c = true) noexcept;
    void stroke_rect(int x, int y, int w, int h, bool c = true) noexcept;
    void round_rect(int x, int y, int w, int h, int r = 2, bool c = true) noexcept;
    void fill_round_rect(int x, int y, int w, int h, int r = 2, bool c = true) noexcept;

    int measure_text(std::string_view str) const noexcept;
    void text(std::string_view str, int x, int y, bool c = true, int max_w = LCD_WIDTH) noexcept;
    void icon7(std::string_view name, int x, int y, bool c = true) noexcept;

private:
    void vline(int x, int y, int h, bool c) noexcept;
    void blit_glyph(int x, int y, int w, const uint8_t* rows, bool c) noexcept;

    alignas(8) std::array<uint8_t, LCD_BUFFER_SIZE> buffer_{};
    bool dirty_{true};
    bool inverted_{false};
};

} // namespace ev3menu

#endif // EV3_MENU_CANVAS_HPP
