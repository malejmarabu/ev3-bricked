package dev.bricked.hardware;

import dev.bricked.internal.io.EV3NativeBridge;

/**
 * SafetySupervisor - Hardware and process watchdog to protect robot against crashes.
 */
public final class SafetySupervisor {

    private SafetySupervisor() {}

    /**
     * Arm watchdog. If application fails to call pet() within timeoutMs,
     * motors will be automatically emergency stopped.
     */
    public static void enableWatchdog(int timeoutMs) {
        if (EV3NativeBridge.isLoaded()) {
            EV3NativeBridge.watchdogArm(timeoutMs);
        }
    }

    /**
     * Pet the watchdog (resets timer countdown).
     */
    public static void pet() {
        if (EV3NativeBridge.isLoaded()) {
            EV3NativeBridge.watchdogPet();
        }
    }

    /**
     * Disarm the watchdog.
     */
    public static void disableWatchdog() {
        if (EV3NativeBridge.isLoaded()) {
            EV3NativeBridge.watchdogArm(0);
        }
    }

    /**
     * Immediate emergency stop of all motors and engage brakes.
     */
    public static void emergencyStopAll() {
        if (EV3NativeBridge.isLoaded()) {
            EV3NativeBridge.emergencyStopAll();
        }
    }
}
