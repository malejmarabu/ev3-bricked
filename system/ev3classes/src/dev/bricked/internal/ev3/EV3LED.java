package dev.bricked.internal.ev3;

import dev.bricked.hardware.AdvancedLED;
import dev.bricked.internal.io.EV3NativeBridge;

/**
 * The lights around the buttons. Patterns run in the kernel, so they do not
 * depend on how busy the program is.
 */
public class EV3LED implements AdvancedLED
{
    public static final int COLOR_NONE = 0;
    public static final int COLOR_GREEN = 1;
    public static final int COLOR_RED = 2;
    public static final int COLOR_ORANGE = 3;

    public static final int PATTERN_ON = 0;
    public static final int PATTERN_BLINK = 1;
    public static final int PATTERN_HEARTBEAT = 2;

    private int left, right;
    private Thread blinker;

    private synchronized void show(int left, int right)
    {
        this.left = left;
        this.right = right;
        EV3NativeBridge.ledSet(left, right);
    }

    @Override
    public void setLeft(int color)
    {
        stopBlink();
        show(color, right);
    }

    @Override
    public void setRight(int color)
    {
        stopBlink();
        show(left, color);
    }

    @Override
    public void setBoth(int color)
    {
        stopBlink();
        show(color, color);
    }

    @Override
    public void off()
    {
        setBoth(OFF);
    }

    /**
     * {@inheritDoc}
     * 0 off, 1-3 green, red, orange, 4-6 blinking, 7-9 a double flash like a heart.
     */
    @Override
    public void setPattern(int pattern)
    {
        if (pattern < 0 || pattern > 9)
            throw new IllegalArgumentException("The pattern is 0-9");
        setBoth(pattern == 0 ? OFF : (pattern - 1) % 3 + 1);
        if (pattern > 3)
            EV3NativeBridge.ledTrigger(pattern < 7 ? "timer" : "heartbeat");
    }

    public void setPattern(int color, int pattern)
    {
        setPattern(color == 0 ? 0 : pattern * 3 + color);
    }

    @Override
    public void setLeds(boolean leftGreen, boolean leftRed, boolean rightGreen, boolean rightRed)
    {
        stopBlink();
        show((leftGreen ? GREEN : 0) | (leftRed ? RED : 0), (rightGreen ? GREEN : 0) | (rightRed ? RED : 0));
    }

    @Override
    public void setRawMask(int mask)
    {
        setLeds((mask & LED_LEFT_GREEN) != 0, (mask & LED_LEFT_RED) != 0,
                (mask & LED_RIGHT_GREEN) != 0, (mask & LED_RIGHT_RED) != 0);
    }

    @Override
    public void setLeftColor(int color)
    {
        setLeft(color);
    }

    @Override
    public void setRightColor(int color)
    {
        setRight(color);
    }

    /** {@inheritDoc} */
    @Override
    public synchronized void blink(final int leftColor, final int rightColor, int periodMs)
    {
        stopBlink();
        final int half = Math.max(50, periodMs / 2);
        blinker = new Thread("LED")
        {
            @Override
            public void run()
            {
                for (boolean on = true; step(this, on ? leftColor : OFF, on ? rightColor : OFF); on = !on)
                {
                    try {
                        Thread.sleep(half);
                    } catch (InterruptedException e) {
                        return;
                    }
                }
            }
        };
        blinker.setDaemon(true);
        blinker.start();
    }

    private synchronized boolean step(Thread who, int left, int right)
    {
        if (blinker != who)
            return false;
        show(left, right);
        return true;
    }

    @Override
    public synchronized void stopBlink()
    {
        if (blinker == null)
            return;
        blinker.interrupt();
        blinker = null;
        show(OFF, OFF);
    }
}
