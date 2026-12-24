package dev.bricked;

import dev.bricked.internal.io.Core;

/** Color sensor of the EV3. */
public class ColorSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public ColorSensor(Port port) { super(port); }

    /** Color of the surface. */
    public Color getColor() { return Color.values()[Core.colorGetColor(port)]; }

    /** Reflected light, 0 to 100 %. */
    public int getReflected() { return Core.colorGetReflected(port); }

    /** Light of the surroundings, 0 to 100 %. */
    public int getAmbient() { return Core.colorGetAmbient(port); }

    /** Red, green and blue, 0 to 1020. */
    public int[] getRgb() { return Core.colorGetRgb(port); }
}
