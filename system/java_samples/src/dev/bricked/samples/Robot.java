package dev.bricked.samples;

import java.io.IOException;

import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.robotics.chassis.Chassis;
import dev.bricked.robotics.chassis.Wheel;
import dev.bricked.robotics.chassis.WheeledChassis;
import dev.bricked.robotics.navigation.MovePilot;
import dev.bricked.utility.PilotProps;

/**
 * A robot with two driven wheels. Its dimensions come from the sample PilotParams;
 * the defaults fit the wheels of the EV3 set and motors in the ports B and C.
 * Distances are in millimetres.
 */
final class Robot {
    final EV3LargeRegulatedMotor left, right;
    final Chassis chassis;
    final MovePilot pilot;

    Robot() throws IOException {
        PilotProps settings = settings();
        double wheel = Double.parseDouble(settings.getProperty(PilotProps.KEY_WHEELDIAMETER));
        double track = Double.parseDouble(settings.getProperty(PilotProps.KEY_TRACKWIDTH));
        boolean reverse = Boolean.parseBoolean(settings.getProperty(PilotProps.KEY_REVERSE));
        left = motor(settings.getProperty(PilotProps.KEY_LEFTMOTOR));
        right = motor(settings.getProperty(PilotProps.KEY_RIGHTMOTOR));
        chassis = new WheeledChassis(new Wheel[] {
            WheeledChassis.modelWheel(left, wheel).offset(track / 2).invert(reverse),
            WheeledChassis.modelWheel(right, wheel).offset(-track / 2).invert(reverse)
        }, WheeledChassis.TYPE_DIFFERENTIAL);
        pilot = new MovePilot(chassis);
        pilot.setLinearSpeed(150);
        pilot.setAngularSpeed(90);
    }

    /** The saved dimensions, or the defaults. */
    static PilotProps settings() throws IOException {
        PilotProps settings = new PilotProps();
        settings.setProperty(PilotProps.KEY_WHEELDIAMETER, "56");
        settings.setProperty(PilotProps.KEY_TRACKWIDTH, "120");
        settings.setProperty(PilotProps.KEY_LEFTMOTOR, "B");
        settings.setProperty(PilotProps.KEY_RIGHTMOTOR, "C");
        settings.setProperty(PilotProps.KEY_REVERSE, "false");
        settings.loadPersistentValues();
        return settings;
    }

    private static EV3LargeRegulatedMotor motor(String port) {
        return new EV3LargeRegulatedMotor(LocalEV3.get().getPort(port));
    }

    void close() {
        left.stop(true);
        right.stop();
        left.close();
        right.close();
    }
}
