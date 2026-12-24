package dev.bricked;

import dev.bricked.internal.io.Core;
import java.util.function.IntConsumer;

/**
 * Motor of the EV3 or NXT. Angles are in degrees, speeds in degrees per second.
 *
 * <pre>
 * Motor motor = new Motor(Port.A);
 * motor.runAngle(360);   // one turn
 * </pre>
 *
 * <p>The moves wait for the end unless wait is false. All methods throw
 * {@link dev.bricked.hardware.DeviceException} when the motor is not connected.
 */
public class Motor {
    final int port;

    /** The motor in a socket, A to D. */
    public Motor(Port port) { this(port, false); }

    /** With reverse the motor turns the other way. */
    public Motor(Port port, boolean reverse) {
        this.port = port.ordinal();
        Core.motorSetReverse(this.port, reverse);
    }

    /** The socket of the motor. */
    public Port getPort() { return Port.values()[port]; }
    /** False when the motor was unplugged. */
    public boolean isConnected() { return Core.motorConnected(port); }
    /** Name of the driver, e.g. "lego-ev3-l-motor". */
    public String getName() { return Core.motorGetName(port); }
    /** Angle since the start or since {@link #resetPosition()}. */
    public int getPosition() { return Core.motorGetPosition(port); }
    /** Present speed. */
    public int getSpeed() { return Core.motorGetSpeed(port); }
    /** The fastest speed of this motor. Higher ones are limited to it. */
    public int getMaxSpeed() { return Core.motorGetMaxSpeed(port); }
    /** A movement has not ended yet. */
    public boolean isRunning() { return Core.motorIsRunning(port); }
    /** Something blocks the motor. */
    public boolean isStalled() { return Core.motorIsStalled(port); }
    /** The motor keeps its position, see {@link Stop#HOLD}. */
    public boolean isHolding() { return Core.motorIsHolding(port); }

    /** Turns until {@link #stop()} is called. */
    public void run(int speed) { Core.motorRun(port, speed); }
    /** Turns with the speed 360. */
    public void run() { run(360); }
    /** Sets the power from -100 to 100 % without a regulation of the speed. */
    public void runDirect(int power) { Core.motorRunDirect(port, power); }

    /** Turns by an angle. */
    public void runAngle(int angle, int speed, Stop stop, boolean wait) {
        Core.motorRunAngle(port, angle, speed, stop.ordinal());
        if (wait) await();
    }
    /** Turns by an angle and waits for the end. */
    public void runAngle(int angle, int speed, Stop stop) { runAngle(angle, speed, stop, true); }
    /** Turns by an angle, waits for the end and holds the position. */
    public void runAngle(int angle, int speed) { runAngle(angle, speed, Stop.HOLD); }
    /** Turns by an angle with the speed 360. */
    public void runAngle(int angle) { runAngle(angle, 360); }

    /** Turns to a position. */
    public void runTarget(int position, int speed, Stop stop, boolean wait) {
        Core.motorRunTarget(port, position, speed, stop.ordinal());
        if (wait) await();
    }
    /** Turns to a position and waits for the end. */
    public void runTarget(int position, int speed, Stop stop) { runTarget(position, speed, stop, true); }
    /** Turns to a position, waits for the end and holds the position. */
    public void runTarget(int position, int speed) { runTarget(position, speed, Stop.HOLD); }
    /** Turns to a position with the speed 360. */
    public void runTarget(int position) { runTarget(position, 360); }

    /** Turns for some time. */
    public void runTime(int timeMs, int speed, Stop stop, boolean wait) {
        Core.motorRunTime(port, timeMs, speed, stop.ordinal());
        if (wait) await();
    }
    /** Turns for some time and waits for the end. */
    public void runTime(int timeMs, int speed, Stop stop) { runTime(timeMs, speed, stop, true); }
    /** Turns for some time, waits for the end and brakes. */
    public void runTime(int timeMs, int speed) { runTime(timeMs, speed, Stop.BRAKE); }
    /** Turns for some time with the speed 360. */
    public void runTime(int timeMs) { runTime(timeMs, 360); }

    /** Waits until the motor stops. False when the time is up (0 = no limit). */
    public boolean await(int timeoutMs) { return Core.motorWait(port, timeoutMs); }
    /** Waits until the motor stops. */
    public void await() { await(0); }

    /** Waits for several motors. False when the time is up (0 = no limit). */
    public static boolean awaitAllStopped(int timeoutMs, Motor... motors) {
        int mask = 0;
        for (Motor m : motors) mask |= 1 << (m.port - Port.A.ordinal());
        return Core.motorWaitAll(mask, timeoutMs);
    }
    /** Waits for several motors. */
    public static void awaitAllStopped(Motor... motors) { awaitAllStopped(0, motors); }

    /** Ends the movement. */
    public void stop(Stop stop) { Core.motorStop(port, stop.ordinal()); }
    /** Ends the movement and brakes. */
    public void stop() { stop(Stop.BRAKE); }
    /** Stops and keeps the position. */
    public void hold() { stop(Stop.HOLD); }

    /** The present angle becomes the position. */
    public void resetPosition(int position) { Core.motorResetPosition(port, position); }
    /** The present angle becomes zero. */
    public void resetPosition() { resetPosition(0); }
    /** Time to reach the maximum speed and to stop from it. 0 is the default, half a second. */
    public void setRamp(int upMs, int downMs) { Core.motorSetRamp(port, upMs, downMs); }

    /** Calls the callback with the position from another thread after every movement. */
    public void onStop(IntConsumer callback) {
        int[] seen = {Core.motorWaitStops(port, -1, 0)};
        Background.repeat(() -> {
            Core.motorWaitStops(port, seen[0]++, 0);
            callback.accept(getPosition());
        });
    }
}
