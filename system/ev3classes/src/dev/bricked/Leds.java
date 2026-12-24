package dev.bricked;

import dev.bricked.internal.io.Core;

/** Lights under the buttons. */
public final class Leds {
    private Leds() {}

    /** Both lights. */
    public static void set(LedColor both) { set(both, both); }

    /** The left and the right light. */
    public static void set(LedColor left, LedColor right) { Core.ledSet(left.ordinal(), right.ordinal()); }

    /** Turns the lights off. */
    public static void off() { set(LedColor.OFF); }
}
