package dev.bricked;

import dev.bricked.internal.io.Core;

/** Infrared sensor of the EV3 and its remote control. */
public class InfraredSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public InfraredSensor(Port port) { super(port); }

    /** Distance of an obstacle, 0 to 100 %. */
    public int getProximity() { return Core.infraredGetProximity(port); }

    /** Beacon of channel 1. */
    public int[] getBeacon() { return getBeacon(1); }

    /** Heading from -25 to 25 and distance from 0 to 100, or null when it is not seen. */
    public int[] getBeacon(int channel) { return Core.infraredGetBeacon(port, channel); }

    /** Pressed button on the channel 1. */
    public int getButton() { return getButton(1); }

    /** Pressed button of the remote control, 0 = none. */
    public int getButton(int channel) { return Core.infraredGetButton(port, channel); }
}
