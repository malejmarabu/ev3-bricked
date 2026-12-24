package dev.bricked;

import dev.bricked.internal.io.Core;

/** Touch sensor of the EV3 or NXT. */
public class TouchSensor extends Sensor {
    /** The sensor in a socket, S1 to S4. */
    public TouchSensor(Port port) { super(port); }

    /** Is the button pressed? */
    public boolean isPressed() { return Core.touchIsPressed(port); }
}
