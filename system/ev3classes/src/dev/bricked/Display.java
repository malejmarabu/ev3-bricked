package dev.bricked;

import dev.bricked.internal.io.Core;

/**
 * The screen with 178 x 128 pixels. Drawings appear after update(). Do not use it together
 * with LCD from dev.bricked.hardware.lcd, each of them has its own picture.
 */
public final class Display {
    /** Pixels in a row. */
    public static final int WIDTH = 178;
    /** Number of rows. */
    public static final int HEIGHT = 128;

    private Display() {}

    /** Erases the drawing. */
    public static void clear() { Core.displayClear(); }

    /** Shows the drawing. */
    public static void update() { Core.displayUpdate(); }

    /** Characters are 8 x 8 pixels big. */
    public static void text(int x, int y, String text, boolean invert) {
        Core.displayText(x, y, text, invert);
    }

    /** Text, a character has 8 x 8 pixels. */
    public static void text(int x, int y, String text) { text(x, y, text, false); }

    /** One point. */
    public static void pixel(int x, int y, boolean black) {
        Core.displayPixel(x, y, black);
    }

    /** One black point. */
    public static void pixel(int x, int y) { pixel(x, y, true); }

    /** Line between two points. */
    public static void line(int x0, int y0, int x1, int y1, boolean black) {
        Core.displayLine(x0, y0, x1, y1, black);
    }

    /** Black line between two points. */
    public static void line(int x0, int y0, int x1, int y1) { line(x0, y0, x1, y1, true); }

    /** Rectangle. */
    public static void rect(int x, int y, int width, int height, boolean fill, boolean black) {
        Core.displayRect(x, y, width, height, fill, black);
    }

    /** Black rectangle with its upper left corner at x, y. */
    public static void rect(int x, int y, int width, int height, boolean fill) { rect(x, y, width, height, fill, true); }

    /** Black rectangle with its upper left corner at x, y. */
    public static void rect(int x, int y, int width, int height) { rect(x, y, width, height, false); }

    /** Circle around the point. */
    public static void circle(int x, int y, int radius, boolean fill, boolean black) {
        Core.displayCircle(x, y, radius, fill, black);
    }

    /** Black circle around the point x, y. */
    public static void circle(int x, int y, int radius, boolean fill) { circle(x, y, radius, fill, true); }

    /** Black circle around the point x, y. */
    public static void circle(int x, int y, int radius) { circle(x, y, radius, false); }

    /** One bit for a pixel, the lowest bit is left. Rows start at a new byte. */
    public static void bitmap(int x, int y, int width, int height, byte[] data) {
        if (data.length < (width + 7) / 8 * height) throw new IllegalArgumentException("the bitmap is too short");
        Core.displayBitmap(x, y, width, height, data);
    }
}
