package dev.bricked.internal.io;

/**
 * The only door from Java to the hardware: direct calls of libev3native.so, which
 * stands on the same library (libev3core) as the menu, Python and C++ programs.
 *
 * Motor ports are 0-3 (A-D), sensor ports 0-3 (S1-S4). The functions port* take
 * 0-7, sensor ports first.
 */
public final class EV3NativeBridge {

    public static final Throwable loadError = load();

    private EV3NativeBridge() {}

    private static Throwable load() {
        try {
            System.loadLibrary("ev3native");
            return null;
        } catch (Throwable first) {
            try {
                System.load("/usr/lib/libev3native.so");
                return null;
            } catch (Throwable ignored) {
                return first;
            }
        }
    }

    /** False on a computer, where only the classes for remote control work. */
    public static boolean isLoaded() {
        return loadError == null;
    }

    /** Why the last call of this thread failed, e.g. "motor A is not connected". */
    public static native String lastError();

    // Display: 24 bytes per row, 1 bit per pixel, both rows included
    public static native boolean lcdInit();
    public static native void lcdFlush(byte[] buffer, int fromRow, int toRow);

    // Motors, degrees and degrees per second
    public static final int COAST = 0, BRAKE = 1, HOLD = 2;
    public static native boolean motorConnected(int port);
    public static native String motorDriver(int port);
    public static native int motorGetTacho(int port);
    public static native void motorGetAllTacho(int[] out4);
    public static native int motorGetSpeed(int port);
    public static native int motorGetMaxSpeed(int port);
    public static native boolean motorIsRunning(int port);
    public static native boolean motorIsStalled(int port);
    public static native boolean motorSetPwm(int port, int dutyPercent);
    public static native boolean motorStop(int port, int action);
    public static native boolean motorResetPosition(int port);
    /** Time from 0 to the maximum speed and back, in milliseconds. */
    public static native boolean motorSetRamp(int port, int upMs, int downMs);
    public static native boolean motorRunForever(int port, int speed);
    public static native boolean motorRunTo(int port, int speed, int target, int action);
    /** Waits until the motor finishes; timeout 0 = no limit. False after the timeout. */
    public static native boolean motorWait(int port, int timeoutMs);

    // Sensors and ports
    public static native boolean sensorConnected(int port);
    public static native String sensorDriver(int port);
    public static native String sensorModes(int port);
    public static native String sensorMode(int port);
    public static native boolean sensorSetMode(int port, String mode);
    public static native int sensorRead(int port, int[] values);
    public static native float sensorFloat(int port, int index);
    public static native String sensorUnits(int port);
    public static native String portStatus(int port);
    public static native String portMode(int port);
    public static native boolean portSetMode(int port, String mode);
    /** Returns 0 or errno. */
    public static native int i2cTransaction(int port, int address, byte[] write, int writeOffset, int writeLength,
                                            byte[] read, int readOffset, int readLength);

    // Raw serial line of a sensor port; none of them waits
    public static native int uartOpen(int port);
    public static native int uartSetSpeed(int fd, int baud);
    public static native int uartRead(int fd, byte[] buffer, int offset, int length);
    public static native int uartWrite(int fd, byte[] buffer, int offset, int length);
    public static native void uartClose(int fd);

    // Buttons, lights (0 off, 1 green, 2 red, 3 orange), battery
    public static native int buttons();
    /** Next press (bit of the button) or release (the bit shifted left by 8), 0 after the timeout. */
    public static native int buttonWait(int timeoutMs);
    public static native void ledSet(int left, int right);
    public static native void ledTrigger(String trigger);
    public static native int batteryGetMilliVolt();
    public static native int batteryGetMilliAmp();

    // Sound, volume in percent
    public static native void soundStartTone(int frequency, int durationMs, int volume);
    /** Returns null or the reason why the file cannot be played. */
    public static native String soundStartFile(String path);
    public static native boolean soundIsPlaying();
    public static native boolean soundWait(int timeoutMs);
    public static native void soundStop();
    public static native void soundSetVolume(int volume);
    public static native int soundGetVolume();

    /** Request for the network service, words separated by tabs, UTF-8. Null = error. */
    public static native byte[] netCall(byte[] request);

    /** Stops all motors when watchdogPet() is not called in time; 0 turns it off. */
    public static native void watchdogArm(int timeoutMs);
    public static native void watchdogPet();
    public static native void emergencyStopAll();
}
