package dev.bricked.internal.ev3;

import dev.bricked.hardware.port.I2CException;
import dev.bricked.hardware.port.I2CPort;
import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;

/**
 * I2C sensors. The sensor is accessed directly, so also those work that the
 * kernel does not know.
 */
public class EV3I2CPort extends EV3IOPort implements I2CPort
{
    private static final int ENOENT = 2, EIO = 5, ENXIO = 6, EOPNOTSUPP = 95, ETIMEDOUT = 110, EREMOTEIO = 121;

    @Override
    public void close()
    {
        if (port != -1)
            switchPort("auto");
        super.close();
    }

    /** {@inheritDoc} The types with 9V power the sensor from the battery. */
    @Override
    public boolean setType(int type)
    {
        switch (type)
        {
        case TYPE_LOWSPEED:
        case TYPE_HIGHSPEED:
            Hardware.check(switchPort("nxt-i2c"));
            return true;
        case TYPE_LOWSPEED_9V:
        case TYPE_HIGHSPEED_9V:
            Hardware.check(switchPort("other-i2c"));
            return true;
        default:
            return false;
        }
    }

    /** {@inheritDoc} */
    @Override
    public void i2cTransaction(int deviceAddress, byte[] writeBuf, int writeOffset, int writeLen,
            byte[] readBuf, int readOffset, int readLen)
    {
        int error = EV3NativeBridge.i2cTransaction(port, deviceAddress, writeBuf, writeOffset, writeLen,
                readBuf, readOffset, readLen);
        if (error == 0)
            return;
        String where = "port " + getName() + ", address 0x" + Integer.toHexString(deviceAddress);
        switch (error)
        {
        case ENXIO:
        case EREMOTEIO:
        case EIO:
            throw new I2CException("No I2C sensor answers (" + where + ")");
        case ETIMEDOUT:
            throw new I2CException("The I2C sensor is too slow (" + where + ")");
        case ENOENT:
        case EOPNOTSUPP:
            throw new I2CException("The port is not set for I2C (" + where + ")");
        default:
            throw new I2CException("I2C error " + error + " (" + where + ")");
        }
    }
}
