package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.Sound;
import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;

/** Text on the display, a light and a sound. */
public class HelloWorld {
    public static void main(String[] args) {
        GraphicsLCD lcd = LocalEV3.get().getGraphicsLCD();
        lcd.setFont(Font.getLargeFont());
        lcd.drawCenteredString("Hello!", 40);
        lcd.setFont(Font.getSmallFont());
        lcd.drawCenteredString("Press any button", 100);
        lcd.refresh();

        Button.LEDPattern(1); // green
        Sound.beepSequenceUp();
        Button.waitForAnyPress();
        Button.LEDPattern(0);
    }
}
