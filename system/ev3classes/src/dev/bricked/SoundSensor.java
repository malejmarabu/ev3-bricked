package dev.bricked;

import dev.bricked.internal.io.Core;

/** Sound sensor of the NXT. */
public class SoundSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public SoundSensor(Port port) { super(port); }

    /** Loudness, 0 to 100 %. */
    public float getLevel() { return Core.loudnessGetLevel(port); }
}
