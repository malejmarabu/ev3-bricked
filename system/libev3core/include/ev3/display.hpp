#ifndef EV3_DISPLAY_HPP
#define EV3_DISPLAY_HPP

#include <cstdint>
#include <string_view>

namespace ev3 {

/// The screen with 178 x 128 pixels, the point 0, 0 is in the upper left corner.
///
/// Drawings appear after update(). Parts outside the screen are left out.
class Display {
public:
    static constexpr int Width = 178;
    static constexpr int Height = 128;

    /// Erases the drawing.
    static void clear();
    /// Shows the drawing.
    static void update();
    /// Text, a character has 8 x 8 pixels. Letters with accents lose them.
    static void text(int x, int y, std::string_view text, bool invert = false);
    /// One point.
    static void pixel(int x, int y, bool black = true);
    /// Line between two points.
    static void line(int x0, int y0, int x1, int y1, bool black = true);
    /// Rectangle with its upper left corner at x, y.
    static void rect(int x, int y, int width, int height, bool fill = false, bool black = true);
    /// Circle around the point x, y.
    static void circle(int x, int y, int radius, bool fill = false, bool black = true);
    /// Picture with one bit for a pixel, the lowest bit is left. Rows start at a new byte.
    static void bitmap(int x, int y, int width, int height, const uint8_t* data);

    // For programs with a picture of their own: rows first to last (both included) of a
    // picture with Stride bytes for a row.
    static constexpr int Stride = 24;
    static void show(const uint8_t* picture, int first = 0, int last = Height - 1);
    static bool is_available();
};

} // namespace ev3

#endif // EV3_DISPLAY_HPP
