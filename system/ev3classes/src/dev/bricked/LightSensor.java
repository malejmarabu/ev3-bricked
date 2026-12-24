package dev.bricked;

import dev.bricked.internal.io.Core;

/** Light sensor of the NXT. */
public class LightSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public LightSensor(Port port) { super(port); }

    /** Reflected light, 0 to 100 %. */
    public float getReflected() { return Core.lightGetReflected(port); }

    /** Light of the surroundings, 0 to 100 %. */
    public float getAmbient() { return Core.lightGetAmbient(port); }
}
