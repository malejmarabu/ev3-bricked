package dev.bricked.internal.io;

import dev.bricked.hardware.DeviceException;

/**
 * Turns failures of the native calls into errors that say what is wrong.
 */
public final class Hardware {

    private Hardware() {}

    /** Throws an understandable error when the program does not run on the brick. */
    public static void require() {
        if (!EV3NativeBridge.isLoaded())
            throw new DeviceException("The motors, sensors and display work only on the EV3 brick",
                    EV3NativeBridge.loadError);
    }

    /** Throws DeviceException with the reason when a command did not succeed. */
    public static void check(boolean ok) {
        if (ok) return;
        String reason = EV3NativeBridge.lastError();
        throw new DeviceException(reason.isEmpty() ? "The device does not respond" : reason);
    }
}
