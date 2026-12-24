package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.DeviceException;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.hardware.port.MotorPort;
import dev.bricked.hardware.port.Port;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.utility.Delay;

/** Turns motors with the buttons and shows their angle and speed. */
public class MotorStudio {
    private static final String[] NAMES = {"A", "B", "C", "D", "All"};
    private static final int ALL = 4;
    private static final int[] SPEEDS = {90, 180, 360, 720, 1000};

    private final GraphicsLCD lcd;
    private final RegulatedMotor[] motors = new RegulatedMotor[ALL];
    private final boolean[] missing = new boolean[ALL];
    private int selected, speed = 2, direction;

    private MotorStudio(GraphicsLCD lcd) {
        this.lcd = lcd;
        Port[] ports = {MotorPort.A, MotorPort.B, MotorPort.C, MotorPort.D};
        // the driver knows the type of the motor, so this class fits the medium one too
        for (int i = 0; i < ALL; i++)
            motors[i] = new EV3LargeRegulatedMotor(ports[i]);
    }

    public static void main(String[] args) {
        MotorStudio studio = new MotorStudio(Intro.show("Motor Studio",
                "UP, DOWN     which motor", "LEFT, RIGHT  turn it", "ENTER        speed", "ESC          exit"));
        studio.run();
    }

    private void run() {
        while (Button.ESCAPE.isUp()) {
            if (direction == 0)
                choose();
            turn(Button.RIGHT.isDown() ? 1 : Button.LEFT.isDown() ? -1 : 0);
            draw();
            Delay.msDelay(30);
        }
        turn(0);
        for (RegulatedMotor motor : motors)
            motor.close();
    }

    private void choose() {
        switch (Button.waitForAnyPress(1)) {
            case Button.ID_UP: selected = (selected + NAMES.length - 1) % NAMES.length; break;
            case Button.ID_DOWN: selected = (selected + 1) % NAMES.length; break;
            case Button.ID_ENTER: speed = (speed + 1) % SPEEDS.length; break;
            default: break;
        }
    }

    private void turn(int wanted) {
        if (wanted == direction)
            return;
        direction = wanted;
        for (int i = 0; i < ALL; i++) {
            if (selected != ALL && selected != i)
                continue;
            try {
                motors[i].setSpeed(SPEEDS[speed]);
                if (wanted > 0) motors[i].forward();
                else if (wanted < 0) motors[i].backward();
                else motors[i].stop(true);
                missing[i] = false;
            } catch (DeviceException e) {
                missing[i] = true;
            }
        }
    }

    private void draw() {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 177, 127, "Motor Studio");
        for (int i = 0; i < NAMES.length; i++) {
            int y = 20 + i * 15;
            if (i == selected)
                lcd.drawRect(4, y - 3, 168, 13);
            lcd.drawString(NAMES[i], 10, y, 0);
            if (i == ALL)
                continue;
            String text = missing[i] ? "not connected"
                    : motors[i].getTachoCount() + " deg  " + motors[i].getRotationSpeed() + " deg/s";
            lcd.drawString(text, 166, y, GraphicsLCD.RIGHT);
        }
        lcd.drawLine(0, 98, 177, 98);
        lcd.drawString("Speed " + SPEEDS[speed] + " deg/s", 8, 102, 0);
        lcd.drawString("LEFT,RIGHT turn  ENTER speed", 5, 115, 0);
        lcd.refresh();
    }
}
