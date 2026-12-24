package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.port.PortInfo;

/** Shows every connected sensor and switches its modes. */
public class SensorStudio {
    private static final String[] NAMES = {"S1", "S2", "S3", "S4"};

    public static void main(String[] args) {
        GraphicsLCD lcd = Intro.show("Sensor Studio",
                "Shows connected sensors.", "", "UP, DOWN  which sensor", "ENTER     its next mode", "ESC       exit");
        PortInfo[] ports = new PortInfo[NAMES.length];
        for (int i = 0; i < ports.length; i++)
            ports[i] = new PortInfo(NAMES[i]);

        int selected = 0;
        while (true) {
            draw(lcd, ports, selected);
            switch (Button.waitForAnyPress(100)) {
                case Button.ID_UP: selected = (selected + 3) % 4; break;
                case Button.ID_DOWN: selected = (selected + 1) % 4; break;
                case Button.ID_ENTER: nextMode(ports[selected]); break;
                case Button.ID_ESCAPE: return;
                default: break;
            }
        }
    }

    private static void nextMode(PortInfo port) {
        String[] modes = port.getModes();
        String current = port.getMode();
        for (int i = 0; i < modes.length; i++) {
            if (modes[i].equals(current)) {
                port.setMode(modes[(i + 1) % modes.length]);
                return;
            }
        }
    }

    private static void draw(GraphicsLCD lcd, PortInfo[] ports, int selected) {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 177, 127, "Sensor Studio");
        for (int i = 0; i < ports.length; i++) {
            int y = 16 + i * 26;
            if (i == selected)
                lcd.drawRect(3, y - 2, 171, 24);
            lcd.drawString(NAMES[i], 8, y + 1, 0);
            if (!ports[i].isConnected()) {
                lcd.drawString("nothing", 28, y + 1, 0);
                continue;
            }
            String driver = String.valueOf(ports[i].getDriver()).replace("lego-", "");
            lcd.drawString(driver + " " + ports[i].getMode(), 28, y + 1, 0);
            lcd.drawString(ports[i].toString(), 28, y + 11, 0);
        }
        lcd.refresh();
    }
}
