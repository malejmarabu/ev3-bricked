package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.hardware.port.MotorPort;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.utility.Delay;

/** Drives to the infrared beacon and stops in front of it. */
public class Follow {
    private static final int SPEED = 400;      // degrees per second
    private static final int NEAR = 10;        // about 7 cm

    public static void main(String[] args) {
        GraphicsLCD lcd = Intro.show("Follow the beacon",
                "Motors in B (left) and C,", "infrared sensor in 4.", "", "Set the remote control to", "channel 1 and turn its", "beacon on.");
        EV3IRSensor sensor = new EV3IRSensor(SensorPort.S4);
        RegulatedMotor left = new EV3LargeRegulatedMotor(MotorPort.B);
        RegulatedMotor right = new EV3LargeRegulatedMotor(MotorPort.C);

        while (Button.ESCAPE.isUp()) {
            int direction = sensor.getBeaconHeading(0);      // -25 left, 25 right
            float distance = sensor.getBeaconDistance(0);
            boolean visible = !Float.isInfinite(distance);

            int forward = visible && distance > NEAR ? SPEED : 0;
            int turn = visible ? direction * 12 : 0;
            drive(left, forward + turn);
            drive(right, forward - turn);

            lcd.clear();
            lcd.drawString(visible ? "Direction " + direction : "The beacon is not visible", 4, 40, 0);
            if (visible)
                lcd.drawString("Distance  " + (int) distance, 4, 56, 0);
            lcd.refresh();
            Delay.msDelay(50);
        }
        left.close();
        right.close();
        sensor.close();
    }

    private static void drive(RegulatedMotor motor, int speed) {
        if (Math.abs(speed) < 20) {
            motor.stop(true);
            return;
        }
        motor.setSpeed(Math.abs(speed));
        if (speed > 0) motor.forward();
        else motor.backward();
    }
}
