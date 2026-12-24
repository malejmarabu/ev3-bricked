package dev.bricked.hardware;

/**
 * Modern interface for independent control of status LEDs beneath EV3 buttons.
 * 
 * EV3 Brick contains 4 physical LEDs controlled via Linux sysfs GPIO:
 * - Left Green, Left Red
 * - Right Green, Right Red
 */
public interface AdvancedLED extends LED {

    public static final int OFF    = 0;
    public static final int NONE   = 0;
    public static final int GREEN  = 1;
    public static final int RED    = 2;
    public static final int ORANGE = 3; // red + green

    public static final int LED_LEFT_RED     = (1 << 0);
    public static final int LED_LEFT_GREEN   = (1 << 1);
    public static final int LED_RIGHT_RED    = (1 << 2);
    public static final int LED_RIGHT_GREEN  = (1 << 3);

    /**
     * Set left side color independently of right side.
     * @param color OFF, GREEN, RED, or ORANGE
     */
    public void setLeft(int color);

    /**
     * Set right side color independently of left side.
     * @param color OFF, GREEN, RED, or ORANGE
     */
    public void setRight(int color);

    /**
     * Set both sides simultaneously.
     * @param color OFF, GREEN, RED, or ORANGE
     */
    public void setBoth(int color);

    /**
     * Turn off all LEDs.
     */
    public void off();

    /**
     * Direct independent control of all 4 LEDs.
     */
    public void setLeds(boolean leftGreen, boolean leftRed, boolean rightGreen, boolean rightRed);

    /**
     * Set raw bitmask (LED_LEFT_RED, LED_LEFT_GREEN, LED_RIGHT_RED, LED_RIGHT_GREEN).
     */
    public void setRawMask(int mask);

    /**
     * Backward compatibility for left side color.
     */
    public void setLeftColor(int color);

    /**
     * Backward compatibility for right side color.
     */
    public void setRightColor(int color);

    /**
     * Start asynchronous blinking without blocking the main thread.
     * @param leftColor left side color when on
     * @param rightColor right side color when on
     * @param periodMs cycle period in milliseconds
     */
    public void blink(int leftColor, int rightColor, int periodMs);

    /**
     * Stop asynchronous blinking if active.
     */
    public void stopBlink();
}
