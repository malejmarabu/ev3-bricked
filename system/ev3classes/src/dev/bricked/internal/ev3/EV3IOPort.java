package dev.bricked.internal.ev3;

import dev.bricked.hardware.port.BasicSensorPort;
import dev.bricked.hardware.port.IOPort;
import dev.bricked.hardware.sensor.EV3SensorConstants;
import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;
import dev.bricked.utility.Delay;

/**
 * Common part of all ports. A port can be opened only once at a time.
 */
public abstract class EV3IOPort implements IOPort, BasicSensorPort, EV3SensorConstants
{
    /** How long a just connected sensor may need to start, EV3 sensors up to 3 s. */
    protected static final int CONNECT_TIMEOUT = 5000;

    private static final EV3IOPort[][] openPorts = new EV3IOPort[EV3Port.MOTOR_PORT + 1][PORTS];

    protected int port = -1;
    protected int typ = -1;
    protected EV3Port ref;
    protected int currentMode = 0;

    /** {@inheritDoc} */
    @Override
    public String getName()
    {
        return ref.getName();
    }

    /** {@inheritDoc} */
    @Override
    public int getMode()
    {
        return currentMode;
    }

    /** {@inheritDoc} */
    @Override
    public int getType()
    {
        return 0;
    }

    /** {@inheritDoc} */
    @Override
    public boolean setMode(int mode)
    {
        currentMode = mode;
        return true;
    }

    /** {@inheritDoc} */
    @Override
    public boolean setType(int type)
    {
        throw new UnsupportedOperationException("This operation is not supported by this sensor");
    }

    /** {@inheritDoc} */
    @Override
    public boolean setTypeAndMode(int type, int mode)
    {
        return setType(type) && setMode(mode);
    }

    /**
     * Opens the port. This is called by EV3Port, programs use Port.open().
     *
     * @return false if the port is already open
     */
    public boolean open(int typ, int port, EV3Port ref)
    {
        Hardware.require();
        synchronized (openPorts)
        {
            if (openPorts[typ][port] != null)
                return false;
            openPorts[typ][port] = this;
            this.port = port;
            this.typ = typ;
            this.ref = ref;
            return true;
        }
    }

    /** {@inheritDoc} */
    @Override
    public void close()
    {
        synchronized (openPorts)
        {
            if (port == -1)
                return;
            openPorts[typ][port] = null;
            port = -1;
        }
    }

    /** {@inheritDoc} The kernel sets the pins by the type of the sensor. */
    @Override
    public boolean setPinMode(int mode)
    {
        return mode == CMD_FLOAT || mode == CMD_AUTOMATIC || mode == CMD_CONNECTED || mode == CMD_DISCONNECTED;
    }

    /**
     * Switches the port, e.g. "auto" or "nxt-i2c". Nothing happens when the port is
     * already in that mode, because a switch restarts the sensor.
     */
    protected boolean switchPort(String mode)
    {
        return mode.equals(EV3NativeBridge.portMode(port)) || EV3NativeBridge.portSetMode(port, mode);
    }

    protected boolean waitForSensor(int timeoutMs)
    {
        long end = System.nanoTime() + timeoutMs * 1000000L;
        while (!EV3NativeBridge.sensorConnected(port))
        {
            if (System.nanoTime() >= end)
                return false;
            Delay.msDelay(20);
        }
        return true;
    }

    /** Closes all ports that the program left open. */
    public static void closeAll()
    {
        for (EV3IOPort[] ports : openPorts)
            for (EV3IOPort p : ports)
                if (p != null)
                    p.close();
    }
}
