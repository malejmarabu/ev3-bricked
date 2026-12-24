package dev.bricked.samples;

import java.io.IOException;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.robotics.localization.OdometryPoseProvider;
import dev.bricked.robotics.navigation.MovePilot;
import dev.bricked.robotics.navigation.Pose;

/**
 * Drives a square and back. The robot should end where it started: if it turns too
 * little or too much, correct the distance between the wheels in PilotParams.
 */
public class PilotTester {
    private static final int SIDE = 300;

    private final GraphicsLCD lcd;
    private final MovePilot pilot;
    private final OdometryPoseProvider position;
    private int line;

    private PilotTester(GraphicsLCD lcd, MovePilot pilot) {
        this.lcd = lcd;
        this.pilot = pilot;
        position = new OdometryPoseProvider(pilot);
    }

    public static void main(String[] args) throws IOException {
        GraphicsLCD lcd = Intro.show("Pilot test", "Drives a square of 30 cm,", "turns around and drives it", "back.", "", "Wheels: see PilotParams", "ESC stops the robot.");
        Robot robot = new Robot();
        new PilotTester(lcd, robot.pilot).run();
        robot.close();
    }

    private void run() {
        for (int direction = 90; direction >= -90; direction -= 180) {
            for (int side = 0; side < 4; side++) {
                pilot.travel(SIDE, true);
                if (!finish()) return;
                pilot.rotate(direction, true);
                if (!finish()) return;
                report();
            }
        }
        lcd.drawString("Finished, press a button", 4, 115, 0);
        lcd.refresh();
        Button.waitForAnyPress();
    }

    /** Waits for the end of the move. False when ESCAPE stopped it. */
    private boolean finish() {
        while (pilot.isMoving()) {
            if (Button.waitForAnyPress(20) == Button.ID_ESCAPE) {
                pilot.stop();
                return false;
            }
        }
        return true;
    }

    private void report() {
        Pose pose = position.getPose();
        lcd.drawString(Math.round(pose.getX()) + ", " + Math.round(pose.getY()) + " mm, "
                + Math.round(pose.getHeading()) + " deg", 4, 4 + 13 * line++, 0);
        lcd.refresh();
    }
}
