package dev.bricked.samples;

import dev.bricked.DriveBase;
import dev.bricked.Motor;
import dev.bricked.Port;
import dev.bricked.hardware.DeviceException;

/** Drives a square. Motors B (left) and C (right). The same as drive_square.py. */
public class DriveSquare {
    public static void main(String[] args) {
        try {
            DriveBase robot = new DriveBase(new Motor(Port.B), new Motor(Port.C), 56, 114);
            for (int i = 0; i < 4; i++) {
                robot.straight(300);
                robot.turn(90);
            }
        } catch (DeviceException e) {
            System.out.println(e.getMessage());
        }
    }
}
