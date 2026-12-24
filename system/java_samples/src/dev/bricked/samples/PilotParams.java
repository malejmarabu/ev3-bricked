package dev.bricked.samples;

import java.io.IOException;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.Sound;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.utility.PilotProps;

/** Sets the dimensions of the robot for the samples Chassis, PilotTester and MapTest. */
public class PilotParams {
    private static final String[] KEYS = {PilotProps.KEY_WHEELDIAMETER, PilotProps.KEY_TRACKWIDTH,
        PilotProps.KEY_LEFTMOTOR, PilotProps.KEY_RIGHTMOTOR, PilotProps.KEY_REVERSE};
    private static final String[] LABELS = {"Wheel diameter", "Between wheels", "Left motor", "Right motor", "Reversed"};

    public static void main(String[] args) throws IOException {
        GraphicsLCD lcd = Intro.show("Robot dimensions",
                "Used by the samples Chassis,", "PilotTester and MapTest.", "", "UP, DOWN     which value", "LEFT, RIGHT  change it", "ENTER        save");
        PilotProps settings = Robot.settings();
        int row = 0;
        while (true) {
            draw(lcd, settings, row);
            switch (Button.waitForAnyPress()) {
                case Button.ID_UP: row = (row + KEYS.length - 1) % KEYS.length; break;
                case Button.ID_DOWN: row = (row + 1) % KEYS.length; break;
                case Button.ID_LEFT: change(settings, row, -1); break;
                case Button.ID_RIGHT: change(settings, row, 1); break;
                case Button.ID_ENTER:
                    settings.storePersistentValues();
                    Sound.beep();
                    return;
                default: return; // ESCAPE, nothing is saved
            }
        }
    }

    private static void change(PilotProps settings, int row, int step) {
        String value = settings.getProperty(KEYS[row]);
        switch (row) {
            case 0:
                value = String.valueOf(Math.max(10, Double.parseDouble(value) + step * 0.5));
                break;
            case 1:
                value = String.valueOf(Math.max(20, Double.parseDouble(value) + step));
                break;
            case 4:
                value = String.valueOf(!Boolean.parseBoolean(value));
                break;
            default:
                value = String.valueOf((char) ('A' + (value.charAt(0) - 'A' + step + 4) % 4));
                break;
        }
        settings.setProperty(KEYS[row], value);
    }

    private static void draw(GraphicsLCD lcd, PilotProps settings, int selected) {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 177, 127, "Robot dimensions");
        for (int i = 0; i < KEYS.length; i++) {
            int y = 22 + i * 17;
            if (i == selected)
                lcd.drawRect(4, y - 4, 168, 15);
            lcd.drawString(LABELS[i], 10, y, 0);
            lcd.drawString(settings.getProperty(KEYS[i]) + (i < 2 ? " mm" : ""), 166, y, GraphicsLCD.RIGHT);
        }
        lcd.drawCenteredString("ENTER save    ESC cancel", 114);
        lcd.refresh();
    }
}
