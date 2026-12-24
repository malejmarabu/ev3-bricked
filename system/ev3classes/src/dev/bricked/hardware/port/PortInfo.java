package dev.bricked.hardware.port;

import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;

/**
 * Any sensor without a class for it: what is connected, its modes and values. The
 * names are the same as in the other languages of the brick.
 *
 * <pre>
 * PortInfo s1 = new PortInfo("S1");
 * if (s1.isConnected()) System.out.println(s1.getDriver() + ": " + s1);
 * </pre>
 */
public class PortInfo {
    private final int port;

    /** @param name S1 to S4 */
    public PortInfo(String name) {
        Hardware.require();
        if (!name.matches("S[1-4]"))
            throw new IllegalArgumentException("Sensor ports are S1, S2, S3 and S4");
        port = name.charAt(1) - '1';
    }

    public PortInfo(Port port) {
        this(port.getName());
    }

    public boolean isConnected() {
        return EV3NativeBridge.sensorConnected(port);
    }

    /** Name of the driver, e.g. "lego-ev3-color", or null when nothing is connected. */
    public String getDriver() {
        return EV3NativeBridge.sensorDriver(port);
    }

    /** Names of all modes, e.g. COL-REFLECT. */
    public String[] getModes() {
        String modes = EV3NativeBridge.sensorModes(port);
        return modes == null || modes.trim().isEmpty() ? new String[0] : modes.trim().split("\\s+");
    }

    public String getMode() {
        return EV3NativeBridge.sensorMode(port);
    }

    public void setMode(String mode) {
        Hardware.check(EV3NativeBridge.sensorSetMode(port, mode));
    }

    /** Values of the current mode as the sensor sends them, empty when nothing is connected. */
    public int[] getValues() {
        int[] values = new int[8];
        int count = EV3NativeBridge.sensorRead(port, values);
        return java.util.Arrays.copyOf(values, Math.max(0, count));
    }

    /** One value with its decimal point, e.g. 12.5 cm. */
    public float getValue(int index) {
        return EV3NativeBridge.sensorFloat(port, index);
    }

    /** The values with their unit. */
    @Override
    public String toString() {
        int count = getValues().length;
        if (count == 0) return "nothing connected";
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < count; i++) {
            float value = getValue(i);
            if (i > 0) text.append(' ');
            if (value == (int) value) text.append((int) value);
            else text.append(value);
        }
        String units = EV3NativeBridge.sensorUnits(port);
        return units == null ? text.toString() : text.append(' ').append(units).toString();
    }
}
