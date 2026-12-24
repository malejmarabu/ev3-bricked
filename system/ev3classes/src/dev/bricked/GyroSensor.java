package dev.bricked;

import dev.bricked.internal.io.Core;

/** Gyroscope of the EV3. */
public class GyroSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public GyroSensor(Port port) { super(port); }

    /** Degrees since reset(). */
    public int getAngle() { return Core.gyroGetAngle(port); }

    /** Degrees per second. */
    public int getRate() { return Core.gyroGetRate(port); }

    /** Sets the angle to zero. The robot must not move. */
    public void reset() { Core.gyroReset(port); }
}
