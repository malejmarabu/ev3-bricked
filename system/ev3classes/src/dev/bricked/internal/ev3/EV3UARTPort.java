package dev.bricked.internal.ev3;

import dev.bricked.hardware.DeviceException;
import dev.bricked.hardware.port.PortInfo;
import dev.bricked.hardware.port.UARTPort;
import dev.bricked.internal.io.EV3NativeBridge;

/**
 * EV3 sensors with a serial line (color, gyro, ultrasonic, infrared). The kernel
 * speaks with the sensor; here only modes are selected and values read. In
 * UART_RAW_MODE the program gets the plain serial line instead.
 */
public class EV3UARTPort extends EV3IOPort implements UARTPort
{
    private static final int DEFAULT_SPEED = 115200;

    private final int[] values = new int[8];
    private String[] modes = {};
    private int raw = -1;

    @Override
    public boolean open(int typ, int port, EV3Port ref)
    {
        if (!super.open(typ, port, ref))
            return false;
        modes = new String[0];
        currentMode = 0;
        switchPort("auto");
        return true;
    }

    @Override
    public synchronized void close()
    {
        closeRaw();
        super.close();
    }

    private void closeRaw()
    {
        if (raw < 0)
            return;
        EV3NativeBridge.uartClose(raw);
        raw = -1;
        switchPort("auto");
    }

    /** {@inheritDoc} */
    @Override
    public synchronized boolean setMode(int mode)
    {
        if (mode == UART_RAW_MODE)
            return openRaw();
        closeRaw();
        if (mode < 0)
            return false;
        if (modes.length == 0 && !connect())
            throw new DeviceException("No EV3 sensor is connected to the port " + getName());
        if (mode >= modes.length || !EV3NativeBridge.sensorSetMode(port, modes[mode]))
            return false;
        return super.setMode(mode);
    }

    private boolean connect()
    {
        if (!waitForSensor(CONNECT_TIMEOUT))
            return false;
        String names = EV3NativeBridge.sensorModes(port);
        modes = names == null ? new String[0] : names.trim().split("\\s+");
        return modes.length > 0;
    }

    private boolean openRaw()
    {
        if (raw >= 0)
            return true;
        if (!switchPort("other-uart"))
            return false;
        int fd = EV3NativeBridge.uartOpen(port);
        if (fd < 0)
            return false;
        raw = fd;
        setBitRate(DEFAULT_SPEED);
        return super.setMode(UART_RAW_MODE);
    }

    /** {@inheritDoc} */
    @Override
    public boolean initialiseSensor(int mode)
    {
        return setMode(mode);
    }

    /** {@inheritDoc} */
    @Override
    public synchronized void resetSensor()
    {
        closeRaw();
        if (modes.length > 0)
            EV3NativeBridge.sensorSetMode(port, modes[0]);
    }

    /** Fills values. A sensor that was unplugged and plugged again gets its mode back. */
    private int read()
    {
        int count = EV3NativeBridge.sensorRead(port, values);
        if (count > 0)
            return count;
        if (connect() && currentMode < modes.length && EV3NativeBridge.sensorSetMode(port, modes[currentMode]))
            count = EV3NativeBridge.sensorRead(port, values);
        if (count <= 0)
            throw new DeviceException("The sensor on the port " + getName() + " was disconnected");
        return count;
    }

    /** {@inheritDoc} */
    @Override
    public synchronized byte getByte()
    {
        read();
        return (byte) values[0];
    }

    /** {@inheritDoc} */
    @Override
    public synchronized void getBytes(byte[] vals, int offset, int len)
    {
        int count = read();
        for (int i = 0; i < len; i++)
            vals[offset + i] = i < count ? (byte) values[i] : 0;
    }

    /** {@inheritDoc} */
    @Override
    public synchronized int getShort()
    {
        read();
        return (short) values[0];
    }

    /** {@inheritDoc} */
    @Override
    public synchronized void getShorts(short[] vals, int offset, int len)
    {
        int count = read();
        for (int i = 0; i < len; i++)
            vals[offset + i] = i < count ? (short) values[i] : 0;
    }

    /** {@inheritDoc} */
    @Override
    public synchronized String getModeName(int mode)
    {
        if (modes.length == 0)
            connect();
        return mode >= 0 && mode < modes.length ? modes[mode] : "Unknown";
    }

    /** {@inheritDoc} The value with its unit. */
    @Override
    public String toString()
    {
        return port == -1 ? "closed" : new PortInfo(getName()).toString();
    }

    /** {@inheritDoc} */
    @Override
    public int write(byte[] buffer, int offset, int len)
    {
        throw new UnsupportedOperationException("Data can be written only in the raw mode, see rawWrite");
    }

    /** {@inheritDoc} */
    @Override
    public int rawRead(byte[] buffer, int offset, int len)
    {
        return rawResult(EV3NativeBridge.uartRead(requireRaw(), buffer, offset, len));
    }

    /** {@inheritDoc} */
    @Override
    public int rawWrite(byte[] buffer, int offset, int len)
    {
        return rawResult(EV3NativeBridge.uartWrite(requireRaw(), buffer, offset, len));
    }

    /** {@inheritDoc} */
    @Override
    public void setBitRate(int bitRate)
    {
        if (EV3NativeBridge.uartSetSpeed(requireRaw(), bitRate) != 0)
            throw new DeviceException("The serial line cannot run at " + bitRate + " bit/s");
    }

    private int requireRaw()
    {
        if (raw < 0)
            throw new IllegalStateException("Call setMode(UART_RAW_MODE) first");
        return raw;
    }

    private int rawResult(int n)
    {
        if (n < 0)
            throw new DeviceException("Error " + -n + " of the serial line on the port " + getName());
        return n;
    }
}
