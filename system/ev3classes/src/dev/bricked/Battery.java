package dev.bricked;

import dev.bricked.internal.io.Core;

/** Battery of the brick. */
public final class Battery {
    private Battery() {}

    /** Voltage in millivolts. */
    public static int getVoltageMv() { return Core.batteryGetVoltageMv(); }
    /** Current in milliamperes. */
    public static int getCurrentMa() { return Core.batteryGetCurrentMa(); }
    /** Charge estimated from the voltage, 0 to 100 %. */
    public static int getPercentage() { return Core.batteryGetPercentage(); }
    /** Is it the rechargeable battery of LEGO? */
    public static boolean isRechargeable() { return Core.batteryIsRechargeable(); }
}
