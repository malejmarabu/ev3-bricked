import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.LCD;
import dev.bricked.hardware.port.PortInfo;

/** Touches the usual parts of the API, to measure how long a program starts. */
public class Start {
    public static void main(String[] args) {
        if (args.length > 0) return;
        LCD.drawString("Hello", 0, 0);
        Button.LEDPattern(1);
        new PortInfo("S1").getValues();
        System.exit(0);
    }
}
