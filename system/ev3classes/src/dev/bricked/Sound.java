package dev.bricked;

import dev.bricked.hardware.DeviceException;
import dev.bricked.internal.io.Core;

/** Speaker of the brick. */
public final class Sound {
    private Sound() {}

    /** Short tones. */
    public static void beep(int count) {
        Core.soundBeep(count);
    }

    /** A short tone. */
    public static void beep() { beep(1); }

    /** A negative volume is the one from the settings. */
    public static void playTone(int frequency, int timeMs, int volume, boolean wait) {
        if (wait) Core.soundPlayTone(frequency, timeMs, volume);
        else Core.soundStartTone(frequency, timeMs, volume);
    }

    /** Plays a tone with a volume from 0 to 100 % and waits for the end. */
    public static void playTone(int frequency, int timeMs, int volume) { playTone(frequency, timeMs, volume, true); }

    /** Plays a tone and waits for the end. The frequency 0 is a pause. */
    public static void playTone(int frequency, int timeMs) { playTone(frequency, timeMs, -1); }

    /** Plays a WAV or RSF file. False if stop() ended it. */
    public static boolean playFile(String path, boolean wait) {
        if (wait ? Core.soundPlayFile(path) : Core.soundStartFile(path)) return true;
        String error = Core.soundLastError();
        if (!error.isEmpty()) throw new DeviceException(error);
        return false;
    }

    /** Plays a WAV or RSF file and waits for the end. */
    public static boolean playFile(String path) { return playFile(path, true); }

    /** A sound is playing. */
    public static boolean isPlaying() { return Core.soundIsPlaying(); }

    /** Waits for the end of the sound. False when the time is up (0 = no limit). */
    public static boolean await(int timeoutMs) {
        return Core.soundWait(timeoutMs);
    }

    /** Waits for the end of the sound. */
    public static boolean await() { return await(0); }

    /** Ends the sound immediately. */
    public static void stop() { Core.soundStop(); }

    /** Volume from the settings, 0 to 100 %. */
    public static int getVolume() { return Core.soundGetVolume(); }

    /** 0 to 100 %, also for the menu. */
    public static void setVolume(int percent) { Core.soundSetVolume(percent); }
}
