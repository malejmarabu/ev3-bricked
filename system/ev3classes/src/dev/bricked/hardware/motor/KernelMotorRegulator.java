package dev.bricked.hardware.motor;

import dev.bricked.internal.io.EV3NativeBridge;
import dev.bricked.internal.io.Hardware;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.robotics.RegulatedMotorListener;

/**
 * Speed and position control by the kernel: it does not take any time of the
 * program and is not disturbed by garbage collection.
 */
public class KernelMotorRegulator implements MotorRegulator
{
    private final int port;
    private final int maxSpeed;

    // the current move
    private float speed;
    private int acceleration;
    private int limit = NO_LIMIT;
    private boolean hold;
    private int rampAcceleration;     // acceleration that the kernel knows
    private int move;                 // number of the move, for the listener
    private boolean announced;        // the listener knows about the move
    private final Object announcement = new Object();

    private boolean stalled;
    private long stalledSince;
    private int stallTime = 1000;

    private RegulatedMotor motor;
    private RegulatedMotorListener listener;

    private KernelMotorRegulator[] group = {};
    private boolean collecting;       // between startSynchronization and endSynchronization
    private boolean pending;

    public KernelMotorRegulator(int port)
    {
        this.port = port;
        int max = EV3NativeBridge.motorGetMaxSpeed(port);
        maxSpeed = max > 0 ? max : 1050;
    }

    /** The kernel has constants for every type of motor, so these are not needed. */
    @Override
    public void setControlParamaters(int typ, float moveP, float moveI, float moveD, float holdP, float holdI,
            float holdD, int offset)
    {
    }

    @Override
    public int getTachoCount()
    {
        return EV3NativeBridge.motorGetTacho(port);
    }

    @Override
    public void resetTachoCount()
    {
        EV3NativeBridge.motorResetPosition(port);
    }

    @Override
    public float getPosition()
    {
        return getTachoCount();
    }

    @Override
    public float getCurrentVelocity()
    {
        return EV3NativeBridge.motorGetSpeed(port);
    }

    @Override
    public int getLimitAngle()
    {
        return limit;
    }

    @Override
    public boolean isMoving()
    {
        return EV3NativeBridge.motorIsRunning(port) && !checkStall();
    }

    @Override
    public boolean isStalled()
    {
        return checkStall();
    }

    /** @param time how long in ms the motor may stand still before it gives up */
    @Override
    public synchronized void setStallThreshold(int error, int time)
    {
        stallTime = time;
    }

    /** A blocked motor is stopped after a while, otherwise rotate() would never end. */
    private synchronized boolean checkStall()
    {
        if (stalled)
            return true;
        if (!EV3NativeBridge.motorIsStalled(port))
        {
            stalledSince = 0;
            return false;
        }
        long now = System.nanoTime();
        if (stalledSince == 0)
            stalledSince = now;
        if (now - stalledSince < stallTime * 1000000L)
            return false;
        EV3NativeBridge.motorStop(port, EV3NativeBridge.HOLD);
        stalled = true;
        return true;
    }

    @Override
    public void newMove(float speed, int acceleration, int limit, boolean hold, boolean waitComplete)
    {
        synchronized (this)
        {
            this.speed = speed;
            this.acceleration = acceleration;
            this.limit = limit;
            this.hold = hold;
            if (collecting)
            {
                pending = true;
                return;
            }
        }
        start();
        if (waitComplete)
            waitComplete();
    }

    private void start()
    {
        finished(move);
        final int current;
        final RegulatedMotorListener l;
        synchronized (this)
        {
            pending = false;
            stalled = false;
            stalledSince = 0;
            current = ++move;
            command();
            l = speed != 0 ? listener : null;
            announced = l != null;
        }
        if (l == null)
            return;
        l.rotationStarted(motor, getTachoCount(), false, System.currentTimeMillis());
        Thread watcher = new Thread("motor " + (char) ('A' + port))
        {
            @Override
            public void run()
            {
                waitStopped();
                finished(current);
            }
        };
        watcher.setDaemon(true);
        watcher.start();
    }

    /** Sends the move to the kernel. */
    private void command()
    {
        int rate = Math.round(Math.abs(speed));
        if (rate == 0)
        {
            EV3NativeBridge.motorStop(port, hold ? EV3NativeBridge.HOLD : EV3NativeBridge.COAST);
            return;
        }
        if (rampAcceleration != acceleration)
        {
            int ramp = (int) Math.min(10000L, maxSpeed * 1000L / Math.max(1, acceleration));
            Hardware.check(EV3NativeBridge.motorSetRamp(port, ramp, ramp));
            rampAcceleration = acceleration;
        }
        boolean ok;
        if (limit == NO_LIMIT || limit == -NO_LIMIT)
            ok = EV3NativeBridge.motorRunForever(port, limit > 0 ? rate : -rate);
        else
            ok = EV3NativeBridge.motorRunTo(port, rate, limit, hold ? EV3NativeBridge.HOLD : EV3NativeBridge.COAST);
        Hardware.check(ok);
    }

    /**
     * Tells the listener about the end of a move, exactly once. Who comes second
     * waits until the listener returns, so the next move cannot be announced first.
     */
    private void finished(int number)
    {
        synchronized (announcement)
        {
            RegulatedMotorListener l;
            synchronized (this)
            {
                if (!announced || number != move)
                    return;
                announced = false;
                l = listener;
            }
            if (l != null)
                l.rotationStopped(motor, getTachoCount(), stalled, System.currentTimeMillis());
        }
    }

    @Override
    public synchronized void adjustSpeed(float newSpeed)
    {
        if (speed == 0 || collecting || !isMoving())
            return;
        speed = newSpeed;
        command();
    }

    /** {@inheritDoc} The new acceleration is used from the next move. */
    @Override
    public synchronized void adjustAcceleration(int newAcc)
    {
        acceleration = newAcc;
    }

    private void waitStopped()
    {
        while (!EV3NativeBridge.motorWait(port, 100) && isMoving())
        {
        }
    }

    @Override
    public void waitComplete()
    {
        waitStopped();
        finished(move);
    }

    @Override
    public synchronized void addListener(RegulatedMotor motor, RegulatedMotorListener listener)
    {
        this.motor = motor;
        this.listener = listener;
    }

    @Override
    public synchronized RegulatedMotorListener removeListener()
    {
        RegulatedMotorListener old = listener;
        listener = null;
        return old;
    }

    @Override
    public void synchronizeWith(MotorRegulator[] rl)
    {
        KernelMotorRegulator[] members = new KernelMotorRegulator[rl.length];
        for (int i = 0; i < rl.length; i++)
        {
            if (!(rl[i] instanceof KernelMotorRegulator) || rl[i] == this)
                throw new IllegalArgumentException("Only other motors of this brick can be synchronized");
            members[i] = (KernelMotorRegulator) rl[i];
        }
        group = members;
    }

    private synchronized void collect(boolean on)
    {
        collecting = on;
    }

    /** From now on the motors of the group only remember the last command. */
    @Override
    public void startSynchronization()
    {
        collect(true);
        for (KernelMotorRegulator m : group)
            m.collect(true);
    }

    /** Starts the remembered moves at once. */
    @Override
    public void endSynchronization(boolean b)
    {
        collect(false);
        for (KernelMotorRegulator m : group)
            m.collect(false);
        if (pending)
            start();
        for (KernelMotorRegulator m : group)
            if (m.pending)
                m.start();
    }
}
