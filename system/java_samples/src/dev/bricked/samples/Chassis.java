package dev.bricked.samples;

import java.io.IOException;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.robotics.localization.PoseProvider;
import dev.bricked.robotics.navigation.Pose;
import dev.bricked.utility.Delay;

/**
 * Drives with the infrared remote control and shows where the robot is. The chassis
 * computes the speed of both wheels and, from their angles, the position.
 */
public class Chassis {
    public static void main(String[] args) throws IOException {
        GraphicsLCD lcd = Intro.show("Remote control",
                "Infrared sensor in 4,", "remote control: channel 1.", "", "Left buttons: left wheel", "Right buttons: right wheel", "", "Wheels: see PilotParams");
        EV3IRSensor sensor = new EV3IRSensor(SensorPort.S4);
        Robot robot = new Robot();
        PoseProvider position = robot.chassis.getPoseProvider();
        double fastest = robot.chassis.getMaxLinearSpeed() * 0.6, turning = robot.chassis.getMaxAngularSpeed() * 0.3;

        int last = 0;
        while (Button.ESCAPE.isUp()) {
            int command = sensor.getRemoteCommand(0);
            if (command != last) {
                last = command;
                int left = wheel(command, 1), right = wheel(command, 3);
                robot.chassis.setVelocity(fastest * (left + right) / 2, turning * (right - left) / 2);
            }
            Pose pose = position.getPose();
            lcd.clear();
            lcd.drawString("x " + Math.round(pose.getX()) + " mm", 4, 30, 0);
            lcd.drawString("y " + Math.round(pose.getY()) + " mm", 4, 46, 0);
            lcd.drawString("heading " + Math.round(pose.getHeading()) + " deg", 4, 62, 0);
            lcd.refresh();
            Delay.msDelay(50);
        }
        robot.close();
        sensor.close();
    }

    /** Direction of one wheel: 1, 0 or -1. Codes 5 to 8 are two buttons at once. */
    private static int wheel(int command, int forwardButton) {
        boolean left = forwardButton == 1;
        if (command == forwardButton || command == 5 || command == (left ? 6 : 7)) return 1;
        if (command == forwardButton + 1 || command == 8 || command == (left ? 7 : 6)) return -1;
        return 0;
    }
}
