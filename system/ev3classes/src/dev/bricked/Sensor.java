package dev.bricked;

import dev.bricked.internal.io.Core;

/**
 * Any sensor. The classes like {@link TouchSensor} are easier for the common ones: every
 * reading switches the sensor to the mode that it needs, which takes about 0.2 s when the
 * mode changes.
 *
 * <p>All methods throw {@link dev.bricked.hardware.DeviceException} when the sensor is not
 * connected.
 */
public class Sensor {
    final int port;

    /** Waits for a sensor that is plugged in but not ready yet, e.g. right after the start. */
    public Sensor(Port port) {
        this.port = port.ordinal();
        Core.sensorOpen(this.port, 5000);
    }

    /** The socket of the sensor. */
    public Port getPort() { return Port.values()[port]; }
    /** False when the sensor was unplugged. */
    public boolean isConnected() { return Core.sensorConnected(port); }
    /** Name of the driver, e.g. "lego-ev3-color". */
    public String getName() { return Core.sensorGetName(port); }
    /** Name of the mode, e.g. "COL-REFLECT". */
    public String getMode() { return Core.sensorGetMode(port); }
    /** Switches to one of {@link #getModes()}. */
    public void setMode(String name) { Core.sensorSetMode(port, name); }
    /** Names of all modes. */
    public String[] getModes() { return Core.sensorGetModes(port).split(" "); }
    /** Unit of the values, e.g. "cm". Empty when there is none. */
    public String getUnits() { return Core.sensorGetUnits(port); }

    /** The first value of the mode as a whole number. */
    public int getValue() { return getValue(0); }
    /** One value of the mode as a whole number. */
    public int getValue(int index) { return Core.sensorGetValue(port, index); }
    /** The first value with its decimal places, in {@link #getUnits()}. */
    public float getFloatValue() { return getFloatValue(0); }
    /** One value with its decimal places, in {@link #getUnits()}. */
    public float getFloatValue(int index) { return Core.sensorGetFloatValue(port, index); }
    /** All values of the mode. */
    public int[] getValues() { return Core.sensorGetValues(port); }

    /** Sends a command of the driver, e.g. a calibration. */
    public void command(String name) { Core.sensorCommand(port, name); }
}
