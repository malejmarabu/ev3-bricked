import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.util.Arrays;
import java.util.TreeSet;

import dev.bricked.hardware.port.AnalogPort;
import dev.bricked.hardware.port.I2CPort;
import dev.bricked.hardware.port.UARTPort;
import dev.bricked.hardware.sensor.BaseSensor;
import dev.bricked.hardware.sensor.DexterPressureSensor250;
import dev.bricked.hardware.sensor.HiTechnicBarometer;
import dev.bricked.hardware.sensor.MindsensorsDistanceSensorV2;
import dev.bricked.hardware.sensor.MindsensorsLineLeader;
import dev.bricked.hardware.sensor.SensorMode;

/**
 * Opens all classes of sensors at an imaginary port, reads their modes and calls all
 * their getters. Runs on a computer.
 *
 * usage: java SensorTest [directory with the classes of the sensors]
 */
public class SensorTest {
    private static int failures;

    static void check(boolean ok, String text) {
        if (!ok) failures++;
        System.out.println((ok ? "ok    " : "FAIL  ") + text);
    }

    /** A port that gives the voltage, or the same two bytes again and again. */
    static Object port(Class<?> type, final float volts, final int... bytes) {
        return Proxy.newProxyInstance(SensorTest.class.getClassLoader(), new Class<?>[] {type}, new InvocationHandler() {
            @Override
            public Object invoke(Object self, Method m, Object[] a) {
                if (m.getName().equals("i2cTransaction")) {
                    for (int i = 0; i < (Integer) a[6]; i++)
                        ((byte[]) a[4])[(Integer) a[5] + i] = (byte) bytes[i % bytes.length];
                    return null;
                }
                if (m.getName().equals("getBytes")) Arrays.fill((byte[]) a[0], (Integer) a[1], (Integer) a[1] + (Integer) a[2], (byte) bytes[0]);
                if (m.getName().equals("getShorts")) Arrays.fill((short[]) a[0], (Integer) a[1], (Integer) a[1] + (Integer) a[2], (short) bytes[0]);
                Class<?> r = m.getReturnType();
                if (r == boolean.class) return true;
                if (r == float.class) return volts;
                if (r == int.class) return bytes[0];
                if (r == byte.class) return (byte) bytes[0];
                return r == String.class ? "test" : null;
            }
        });
    }

    static void near(float value, float wanted, String text) {
        check(Math.abs(value - wanted) <= Math.abs(wanted) * 0.01f, text + " " + value + " (wanted " + wanted + ")");
    }

    public static void main(String[] args) throws Exception {
        TreeSet<String> names = new TreeSet<String>(Arrays.asList(new File(args[0]).list()));
        int sensors = 0, getters = 0;
        for (String file : names) {
            if (!file.endsWith(".class") || file.contains("$")) continue;
            Class<?> c = Class.forName("dev.bricked.hardware.sensor." + file.substring(0, file.length() - 6));
            if (!BaseSensor.class.isAssignableFrom(c) || Modifier.isAbstract(c.getModifiers())) continue;
            if (Arrays.asList("BaseSensor", "AnalogSensor", "UARTSensor", "I2CSensor", "RFIDSensor", "RCXRotationSensor").contains(c.getSimpleName())) continue;
            BaseSensor sensor = null;
            for (Constructor<?> k : c.getConstructors()) {
                Class<?>[] p = k.getParameterTypes();
                if (p.length == 1 && (p[0] == AnalogPort.class || p[0] == I2CPort.class || p[0] == UARTPort.class)) {
                    try {
                        sensor = (BaseSensor) k.newInstance(port(p[0], 2.5f, 1, 2));
                    } catch (InvocationTargetException e) {
                        check(false, c.getSimpleName() + ": " + e.getCause());
                    }
                }
            }
            if (sensor == null) { System.out.println("      no port for " + c.getSimpleName()); continue; }
            sensors++;
            StringBuilder text = new StringBuilder(c.getSimpleName());
            boolean ok = true;
            try {
                if (!c.getSimpleName().equals("SumoEyesSensor"))
                for (String mode : sensor.getAvailableModes()) {
                    SensorMode m = sensor.getMode(mode);
                    float[] sample = new float[m.sampleSize() + 4];
                    Arrays.fill(sample, 12345);
                    m.fetchSample(sample, 2);
                    // must write to the right place, and only there
                    ok &= sample[0] == 12345 && sample[1] == 12345 && sample[2] != 12345 && sample[sample.length - 1] == 12345 && sample[sample.length - 2] == 12345;
                }
                if (!ok) text.append(" writes a sample to a wrong place");
                int own = 0;
                for (Method m : c.getMethods()) {
                    if (m.getDeclaringClass() != c || m.getParameterTypes().length > 0 || m.getReturnType() == void.class || m.getName().endsWith("Mode")) continue;
                    if (!m.getName().startsWith("get") && !m.getName().startsWith("is")) continue;
                    Object v = m.invoke(sensor);
                    own++;
                    text.append(' ').append(m.getName().replaceFirst("^get", "")).append('=').append(v instanceof float[] ? Arrays.toString((float[]) v) : v instanceof int[] ? Arrays.toString((int[]) v) : v);
                }
                getters += own;
                ok &= own > 0;
            } catch (InvocationTargetException e) {
                ok = false;
                text.append(' ').append(e.getCause());
            } catch (RuntimeException e) {
                ok = false;
                text.append(' ').append(e);
            }
            check(ok, text.toString());
        }
        System.out.println(sensors + " sensors, " + getters + " getters");

        // values from the datasheets
        near(new MindsensorsDistanceSensorV2((I2CPort) port(I2CPort.class, 0, 0xf4, 0x01)).getDistanceCm(), 50, "500 mm from Mindsensors in cm");
        near(new HiTechnicBarometer((I2CPort) port(I2CPort.class, 0, 0x74, 0xe0)).getPressure(), 101325, "29.92 inHg in Pa");
        near(new HiTechnicBarometer((I2CPort) port(I2CPort.class, 0, 0x00, 0xd7)).getTemperature(), 21.5f, "temperature");
        near(new DexterPressureSensor250((AnalogPort) port(AnalogPort.class, 2.5f, 0)).getPressure(), 124661, "half of the voltage from Dexter in Pa");
        check(new MindsensorsLineLeader((I2CPort) port(I2CPort.class, 0, 55, 80)).getReflectedLight()[0] == 55, "LineLeader gives percents");
        System.out.println("RESULT " + failures + " failures");
        System.exit(failures == 0 ? 0 : 1);
    }
}
