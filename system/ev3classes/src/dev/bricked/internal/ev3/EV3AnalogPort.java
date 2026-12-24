package dev.bricked.internal.ev3;

import dev.bricked.hardware.DeviceException;
import dev.bricked.hardware.port.AnalogPort;
import dev.bricked.internal.io.EV3NativeBridge;

/**
 * Analog sensors. The EV3 touch sensor is recognized by the kernel; NXT sensors
 * are read as a voltage after setType() has said what the sensor needs.
 */
public class EV3AnalogPort extends EV3IOPort implements AnalogPort
{
    private final int[] value = new int[1];
    private int type = TYPE_CUSTOM;
    private boolean voltage;  // the port gives a voltage in mV
    private String driver;

    @Override
    public boolean open(int typ, int port, EV3Port ref)
    {
        if (!super.open(typ, port, ref))
            return false;
        voltage = false;
        driver = null;
        switchPort("auto");
        return true;
    }

    @Override
    public void close()
    {
        if (port != -1)
            switchPort("auto");
        super.close();
    }

    @Override
    public int getType()
    {
        return type;
    }

    /** {@inheritDoc} */
    @Override
    public synchronized boolean setType(int type)
    {
        boolean ok;
        switch (type)
        {
        case TYPE_NO_SENSOR:
        case TYPE_SWITCH:
        case TYPE_TEMPERATURE:
        case TYPE_CUSTOM:
        case TYPE_ANGLE:
            ok = setPinMode(CMD_FLOAT);
            break;
        case TYPE_LIGHT_ACTIVE:
        case TYPE_SOUND_DBA:
            ok = setPinMode(CMD_SET | CMD_PIN5);
            break;
        case TYPE_LIGHT_INACTIVE:
        case TYPE_SOUND_DB:
            ok = setPinMode(CMD_SET);
            break;
        case TYPE_REFLECTION:
            throw new DeviceException("RCX sensors that need power on the signal wire are not supported");
        case TYPE_COLORFULL:
        case TYPE_COLORRED:
        case TYPE_COLORGREEN:
        case TYPE_COLORBLUE:
        case TYPE_COLORNONE:
            throw new DeviceException("The NXT color sensor is not supported, use the EV3 color sensor");
        default:
            return false;
        }
        if (ok)
            this.type = type;
        return ok;
    }

    /** {@inheritDoc} Only pin 5 can be controlled, sensors use it to turn on a light. */
    @Override
    public synchronized boolean setPinMode(int mode)
    {
        if (mode == CMD_CONNECTED || mode == CMD_DISCONNECTED || mode == CMD_AUTOMATIC)
            return true;
        if (mode != CMD_FLOAT && mode != CMD_SET && mode != (CMD_SET | CMD_PIN5))
            return false;
        if (!switchPort("nxt-analog") || !waitForSensor(CONNECT_TIMEOUT))
            throw new DeviceException("Port " + getName() + " cannot read analog sensors");
        voltage = EV3NativeBridge.sensorSetMode(port, mode == (CMD_SET | CMD_PIN5) ? "ANALOG-1" : "ANALOG-0");
        driver = null;
        return voltage;
    }

    private int read()
    {
        if (EV3NativeBridge.sensorRead(port, value) > 0)
            return value[0];
        driver = null;
        if (waitForSensor(CONNECT_TIMEOUT) && EV3NativeBridge.sensorRead(port, value) > 0)
            return value[0];
        throw new DeviceException("No analog sensor is connected to the port " + getName());
    }

    /** {@inheritDoc} */
    @Override
    public synchronized float getPin1()
    {
        int raw = read();
        if (voltage)
            return raw / 1000f;
        if (driver == null)
            driver = String.valueOf(EV3NativeBridge.sensorDriver(port));
        if (driver.equals("lego-ev3-touch"))
            return 0.417f;                 // its identification
        if (driver.equals("lego-nxt-touch"))
            return raw != 0 ? 0f : ADC_REF;
        return raw / 1000f;
    }

    /** {@inheritDoc} */
    @Override
    public synchronized float getPin6()
    {
        int raw = read();
        return voltage ? raw / 1000f : raw != 0 ? ADC_REF : 0f;
    }

    /** {@inheritDoc} */
    @Override
    public void getFloats(float[] vals, int offset, int length)
    {
        float pin1 = getPin1();
        for (int i = 0; i < length; i++)
            vals[offset + i] = pin1;
    }
}
