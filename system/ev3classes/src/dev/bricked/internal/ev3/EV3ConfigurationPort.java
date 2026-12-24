package dev.bricked.internal.ev3;

import dev.bricked.hardware.port.ConfigurationPort;
import dev.bricked.internal.io.EV3NativeBridge;

/**
 * Tells what is connected to a port.
 */
public class EV3ConfigurationPort extends EV3IOPort implements ConfigurationPort
{
    @Override
    public boolean open(int typ, int port, EV3Port ref)
    {
        if (!super.open(typ, port, ref))
            return false;
        if (typ == EV3Port.SENSOR_PORT)
            switchPort("auto");
        return true;
    }

    /** {@inheritDoc} */
    @Override
    public int getPortType()
    {
        boolean motor = typ == EV3Port.MOTOR_PORT;
        String status = EV3NativeBridge.portStatus(motor ? port + PORTS : port);
        if (status == null)
            return CONN_ERROR;
        switch (status)
        {
        case "no-sensor":
        case "no-motor":    return CONN_NONE;
        case "nxt-analog":  return CONN_NXT_DUMB;
        case "nxt-color":   return CONN_NXT_COLOR;
        case "nxt-i2c":     return CONN_NXT_IIC;
        case "ev3-analog":  return CONN_INPUT_DUMB;
        case "ev3-uart":    return CONN_INPUT_UART;
        case "tacho-motor": return CONN_OUTPUT_TACHO;
        case "dc-motor":
        case "led":         return CONN_OUTPUT_DUMB;
        case "error":       return CONN_ERROR;
        default:            return CONN_UNKNOWN;
        }
    }

    /** {@inheritDoc} */
    @Override
    public int getDeviceType()
    {
        boolean motor = typ == EV3Port.MOTOR_PORT;
        String driver = motor ? EV3NativeBridge.motorDriver(port) : EV3NativeBridge.sensorDriver(port);
        if (driver == null)
            return getPortType() == CONN_NONE ? TYPE_NONE : TYPE_UNKNOWN;
        switch (driver)
        {
        case "lego-nxt-touch":   return TYPE_NXT_TOUCH;
        case "lego-nxt-light":   return TYPE_NXT_LIGHT;
        case "lego-nxt-sound":   return TYPE_NXT_SOUND;
        case "lego-nxt-motor":
        case "lego-ev3-l-motor": return TYPE_TACHO;
        case "lego-ev3-m-motor": return TYPE_MINITACHO;
        default:                 return TYPE_UNKNOWN;
        }
    }
}
