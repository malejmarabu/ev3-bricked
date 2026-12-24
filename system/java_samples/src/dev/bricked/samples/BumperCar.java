package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.Key;
import dev.bricked.hardware.KeyListener;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.hardware.port.MotorPort;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.robotics.subsumption.Arbitrator;
import dev.bricked.robotics.subsumption.Behavior;
import dev.bricked.utility.Delay;

/**
 * Drives around and avoids obstacles. It is made of two behaviors: the arbitrator
 * always runs the last one in the list that wants control and interrupts the others.
 */
public class BumperCar {
    private static final int SPEED = 400;
    private static final int NEAR = 25;        // about 18 cm

    private final EV3IRSensor sensor = new EV3IRSensor(SensorPort.S4);
    private final RegulatedMotor left = new EV3LargeRegulatedMotor(MotorPort.B);
    private final RegulatedMotor right = new EV3LargeRegulatedMotor(MotorPort.C);

    public static void main(String[] args) {
        Intro.show("Bumper Car", "Motors in B (left) and C,", "infrared sensor in 4", "looking forward.", "", "ESC stops the car.")
                .drawString("Driving", 4, 50, 0);
        new BumperCar().run();
    }

    private void run() {
        left.setSpeed(SPEED);
        right.setSpeed(SPEED);
        final Drive drive = new Drive();
        final Arbitrator arbitrator = new Arbitrator(new Behavior[] {drive, new Avoid()});
        Button.ESCAPE.addKeyListener(new KeyListener() {
            @Override
            public void keyPressed(Key key) {
                arbitrator.stop();
                drive.suppress();
            }

            @Override
            public void keyReleased(Key key) {}
        });
        arbitrator.go();
        left.close();
        right.close();
        sensor.close();
    }

    /** Drives forward when nothing more important happens. */
    private class Drive implements Behavior {
        private volatile boolean suppressed;

        @Override
        public boolean takeControl() {
            return true;
        }

        @Override
        public void action() {
            suppressed = false;
            left.forward();
            right.forward();
            while (!suppressed)
                Delay.msDelay(10);
            left.stop(true);
            right.stop();
        }

        @Override
        public void suppress() {
            suppressed = true;
        }
    }

    /** Backs up from an obstacle and turns to a random side. */
    private class Avoid implements Behavior {
        @Override
        public boolean takeControl() {
            Delay.msDelay(20); // the sensor measures only a few times per second
            return sensor.getDistanceCm() < NEAR;
        }

        @Override
        public void action() {
            left.rotate(-360, true);
            right.rotate(-360);
            int turn = Math.random() < 0.5 ? 270 : -270;
            left.rotate(turn, true);
            right.rotate(-turn);
        }

        @Override
        public void suppress() {} // nothing is more important
    }
}
