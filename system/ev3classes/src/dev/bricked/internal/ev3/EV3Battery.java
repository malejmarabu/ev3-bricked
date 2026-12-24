package dev.bricked.internal.ev3;

import dev.bricked.hardware.Power;
import dev.bricked.internal.io.EV3NativeBridge;

public class EV3Battery implements Power
{
    @Override
    public int getVoltageMilliVolt()
    {
        return EV3NativeBridge.batteryGetMilliVolt();
    }

    @Override
    public float getVoltage()
    {
        return getVoltageMilliVolt() / 1000f;
    }

    /** {@inheritDoc} The current of the whole brick including the motors. */
    @Override
    public float getBatteryCurrent()
    {
        return EV3NativeBridge.batteryGetMilliAmp() / 1000f;
    }

    /** {@inheritDoc} The brick does not measure the motors separately, so this is always 0. */
    @Override
    public float getMotorCurrent()
    {
        return 0f;
    }
}
