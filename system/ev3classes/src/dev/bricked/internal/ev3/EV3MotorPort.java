package dev.bricked.internal.ev3;

import dev.bricked.hardware.motor.KernelMotorRegulator;
import dev.bricked.hardware.motor.MotorRegulator;
import dev.bricked.hardware.port.TachoMotorPort;
import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;

/**
 * A motor without speed control, with access to its position. The speed is
 * controlled by the regulator, which is a part of the kernel.
 */
public class EV3MotorPort extends EV3IOPort implements TachoMotorPort
{
    protected MotorRegulator regulator;

    /** The motor is left free. */
    @Override
    public void close()
    {
        if (port == -1)
            return;
        EV3NativeBridge.motorStop(port, EV3NativeBridge.COAST);
        super.close();
    }

    /**
     * Low-level method to control a motor.
     *
     * @param power power from 0-100
     * @param mode FORWARD, BACKWARD, STOP or FLOAT
     */
    @Override
    public synchronized void controlMotor(int power, int mode)
    {
        if (mode >= STOP)
            EV3NativeBridge.motorStop(port, mode == FLOAT ? EV3NativeBridge.COAST : EV3NativeBridge.BRAKE);
        else
            Hardware.check(EV3NativeBridge.motorSetPwm(port, mode == BACKWARD ? -power : power));
        currentMode = mode;
    }

    /** returns tachometer count */
    @Override
    public int getTachoCount()
    {
        return EV3NativeBridge.motorGetTacho(port);
    }

    /** resets the tachometer count to 0; */
    @Override
    public void resetTachoCount()
    {
        EV3NativeBridge.motorResetPosition(port);
    }

    /** Both modes are the same on the EV3. */
    @Override
    public void setPWMMode(int mode)
    {
    }

    /** {@inheritDoc} */
    @Override
    public synchronized MotorRegulator getRegulator()
    {
        if (regulator == null)
            regulator = new KernelMotorRegulator(port);
        return regulator;
    }
}
