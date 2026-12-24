package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;

/** The first screen of a sample: what it does and what it needs. */
final class Intro {
    private Intro() {}

    /**
     * Waits for ENTER; ESCAPE ends the program.
     *
     * @param lines at most 7 lines of 27 characters
     * @return the empty display with the small font
     */
    static GraphicsLCD show(String title, String... lines) {
        GraphicsLCD lcd = LocalEV3.get().getGraphicsLCD();
        lcd.setFont(Font.getSmallFont());
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, lcd.getWidth() - 1, lcd.getHeight() - 1, title);
        for (int i = 0; i < lines.length; i++)
            lcd.drawString(lines[i], 8, 20 + i * 12, 0);
        lcd.drawCenteredString("ENTER start    ESC exit", 113);
        lcd.refresh();

        int button;
        do {
            button = Button.waitForAnyPress();
            if (button == Button.ID_ESCAPE)
                System.exit(0);
        } while (button != Button.ID_ENTER);
        lcd.clear();
        return lcd;
    }
}
