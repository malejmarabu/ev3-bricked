package dev.bricked;

import dev.bricked.internal.io.Core;

/**
 * Robot with two driven wheels. Positive angles turn left.
 *
 * <p>Distances are in millimetres, speeds in millimetres and degrees per second. The moves
 * wait for the end unless wait is false. When one motor is missing, the other one stops,
 * too, and the method throws {@link dev.bricked.hardware.DeviceException}.
 */
public class DriveBase {
    private final int drive;

    /** Robot with wheels of 56 mm that are 114 mm apart. */
    public DriveBase(Motor left, Motor right) { this(left, right, 56, 114); }

    /** The sizes are in millimetres, the axle track is the distance of the wheels. */
    public DriveBase(Motor left, Motor right, double wheelDiameter, double axleTrack) {
        drive = Core.driveCreate(left.port, right.port, wheelDiameter, axleTrack);
    }

    /** Drives until stop() is called: millimetres and degrees per second. */
    public void drive(double speed, double turnRate) {
        Core.driveRun(drive, speed, turnRate);
    }

    /** Drives straight until {@link #stop()} or another move. */
    public void drive(double speed) { drive(speed, 0); }

    /** Drives straight. */
    public void straight(double distance, double speed, Stop stop, boolean wait) {
        Core.driveStraight(drive, distance, speed, stop.ordinal());
        if (wait) await();
    }

    /** Drives straight and waits for the end. */
    public void straight(double distance, double speed, Stop stop) { straight(distance, speed, stop, true); }

    /** Drives straight and waits for the end. */
    public void straight(double distance, double speed) { straight(distance, speed, Stop.BRAKE); }

    /** Drives straight with the speed 200 and waits for the end. */
    public void straight(double distance) { straight(distance, 200); }

    /** Turns on the spot. */
    public void turn(double angle, double turnRate, Stop stop, boolean wait) {
        Core.driveTurn(drive, angle, turnRate, stop.ordinal());
        if (wait) await();
    }

    /** Turns on the spot and waits for the end. */
    public void turn(double angle, double turnRate, Stop stop) { turn(angle, turnRate, stop, true); }

    /** Turns on the spot and waits for the end. */
    public void turn(double angle, double turnRate) { turn(angle, turnRate, Stop.BRAKE); }

    /** Turns on the spot with 90 degrees per second and waits for the end. */
    public void turn(double angle) { turn(angle, 90); }

    /** Drives a part of a circle that lies left, with a negative radius right. */
    public void arc(double radius, double angle, double speed, Stop stop, boolean wait) {
        Core.driveArc(drive, radius, angle, speed, stop.ordinal());
        if (wait) await();
    }

    /** Drives a part of a circle and waits for the end. */
    public void arc(double radius, double angle, double speed, Stop stop) { arc(radius, angle, speed, stop, true); }

    /** Drives a part of a circle and waits for the end. */
    public void arc(double radius, double angle, double speed) { arc(radius, angle, speed, Stop.BRAKE); }

    /** Drives a part of a circle with the speed 200 and waits for the end. */
    public void arc(double radius, double angle) { arc(radius, angle, 200); }

    /** Waits for the end of a move. False when the time is up (0 = no limit). */
    public boolean await(int timeoutMs) {
        return Core.driveWait(drive, timeoutMs);
    }

    /** Waits for the end of a move. */
    public void await() { await(0); }

    /** Stops the robot. */
    public void stop(Stop stop) {
        Core.driveStop(drive, stop.ordinal());
    }

    /** Stops the robot and brakes. */
    public void stop() { stop(Stop.BRAKE); }

    /** A move has not ended yet. */
    public boolean isRunning() { return Core.driveIsRunning(drive); }

    /** Millimetres since reset(). */
    public double getDistance() { return Core.driveGetDistance(drive); }

    /** Degrees since reset(). */
    public double getAngle() { return Core.driveGetAngle(drive); }

    /** Sets the distance and the angle to zero. */
    public void reset() { Core.driveReset(drive); }
}
