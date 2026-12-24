package dev.bricked;

/** What a motor does when it has arrived. */
public enum Stop {
    /** Turns freely. */
    COAST,
    /** Brakes, but can be turned by hand. */
    BRAKE,
    /** Keeps the position actively. */
    HOLD
}
