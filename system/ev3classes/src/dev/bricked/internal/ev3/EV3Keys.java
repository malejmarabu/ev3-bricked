package dev.bricked.internal.ev3;

import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;

import dev.bricked.hardware.Keys;
import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.SystemSettings;

/**
 * The buttons of the brick. Waiting is driven by events of the kernel, so a press
 * is seen at once and the processor is free in the meantime.
 */
public class EV3Keys implements Keys
{
    private static final int WAITFOR_RELEASE_SHIFT = 8;
    /** Simulated presses do not come as events, so waiting looks around this often. */
    private static final int SLICE = 100;

    private static volatile int simulatedState;

    private int clickVol = SystemSettings.getIntSetting(VOL_SETTING, 0);
    private int clickLen = SystemSettings.getIntSetting(LEN_SETTING, 50);
    private int clickFreq = SystemSettings.getIntSetting(FREQ_SETTING, 1000);
    private int clicked;   // buttons for which the click was played
    private int seen;      // buttons that the program knows to be pressed

    private Map<Integer, EV3Key> listeners;

    public EV3Keys()
    {
        seen = clicked = EV3NativeBridge.isLoaded() ? getButtons() : 0;
    }

    @Override
    public void discardEvents()
    {
        seen = getButtons();
    }

    @Override
    public int waitForAnyEvent()
    {
        return waitForAnyEvent(0);
    }

    @Override
    public int waitForAnyEvent(int timeout)
    {
        return waitFor(timeout, true);
    }

    @Override
    public int waitForAnyPress()
    {
        return waitForAnyPress(0);
    }

    @Override
    public int waitForAnyPress(int timeout)
    {
        return waitFor(timeout, false);
    }

    /** Returns pressed buttons, released ones are shifted left by 8. 0 after the timeout. */
    private int waitFor(int timeout, boolean releases)
    {
        long end = System.nanoTime() + timeout * 1000000L;
        while (!Thread.currentThread().isInterrupted())
        {
            int now = getButtons();
            int event = (now & ~seen) | (releases ? (seen & ~now) << WAITFOR_RELEASE_SHIFT : 0);
            seen = now;
            if (event != 0)
                return click(event);

            long left = timeout == 0 ? SLICE : (end - System.nanoTime() + 999999) / 1000000;
            if (left <= 0)
                return 0;
            event = EV3NativeBridge.buttonWait((int) Math.min(left, SLICE));
            // A short press may be over already, the next call then reports its release.
            seen = (seen | event) & ID_ALL & ~(event >> WAITFOR_RELEASE_SHIFT);
            if (!releases)
                event &= ID_ALL;
            if (event != 0)
                return click(event);
        }
        return 0;
    }

    private int click(int event)
    {
        if ((event & ID_ALL) != 0 && clickVol > 0 && clickFreq > 0)
            EV3NativeBridge.soundStartTone(clickFreq, clickLen, clickVol);
        clicked |= event & ID_ALL;
        return event;
    }

    @Override
    public int getButtons()
    {
        return EV3NativeBridge.buttons() | simulatedState;
    }

    @Override
    public int readButtons()
    {
        int now = getButtons();
        int pressed = now & ~clicked;
        clicked = now;
        if (pressed != 0)
            click(pressed);
        return now;
    }

    @Override
    public void setKeyClickVolume(int vol)
    {
        clickVol = vol;
    }

    @Override
    public int getKeyClickVolume()
    {
        return clickVol;
    }

    @Override
    public void setKeyClickLength(int len)
    {
        clickLen = len;
    }

    @Override
    public int getKeyClickLength()
    {
        return clickLen;
    }

    @Override
    public void setKeyClickTone(int key, int freq)
    {
        clickFreq = freq;
    }

    @Override
    public int getKeyClickTone(int key)
    {
        return clickFreq;
    }

    public void setSimulatedState(int state)
    {
        simulatedState = state;
    }

    public int getSimulatedState()
    {
        return simulatedState;
    }

    synchronized void addListener(int iCode, EV3Key key)
    {
        if (listeners == null)
        {
            listeners = new ConcurrentHashMap<Integer, EV3Key>();
            Thread thread = new Thread("buttons")
            {
                @Override
                public void run()
                {
                    listen();
                }
            };
            thread.setDaemon(true);
            thread.start();
        }
        listeners.put(iCode, key);
    }

    /** Has its own view of the buttons, so it does not take events from the program. */
    private void listen()
    {
        int known = getButtons();
        while (true)
        {
            int event = EV3NativeBridge.buttonWait(SLICE);
            int now = getButtons();
            int pressed = (now & ~known) | (event & ID_ALL);
            int released = (known & ~now) | (event >> WAITFOR_RELEASE_SHIFT) | (pressed & ~now);
            known = now;
            for (int bit = 1; bit <= ID_ESCAPE; bit <<= 1)
            {
                EV3Key key = listeners.get(bit);
                if (key == null)
                    continue;
                if ((pressed & bit) != 0)
                    key.callListeners(true);
                if ((released & bit) != 0)
                    key.callListeners(false);
            }
        }
    }
}
