package dev.bricked;

import dev.bricked.internal.io.Core;

/** Ultrasonic sensor of the EV3 or NXT. */
public class UltrasonicSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public UltrasonicSensor(Port port) { super(port); }

    /** Millimetres, 2550 if there is nothing. */
    public int getDistance() { return Core.ultrasonicGetDistance(port); }

    /** Is another ultrasonic sensor working near? */
    public boolean isOtherSensorPresent() { return Core.ultrasonicIsOtherSensorPresent(port); }
}
