package dev.bricked.samples.original;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.Key;
import dev.bricked.hardware.KeyListener;
import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3ColorSensor;
import dev.bricked.hardware.sensor.EV3GyroSensor;
import dev.bricked.hardware.sensor.EV3TouchSensor;
import dev.bricked.hardware.sensor.EV3UltrasonicSensor;
import dev.bricked.internal.io.EV3NativeBridge;

/**
 * SensorStudio - Advanced EV3 Sensor Diagnostics & Telemetry Application.
 * Supports auto-detection, live sampling, mode switching and port inspection
 * across all four sensor ports (S1 - S4).
 */
public class SensorStudio {

    private static final int TOTAL_PORTS = 4;
    private static final String[] PORT_NAMES = {"S1", "S2", "S3", "S4"};

    // Application state
    private static volatile boolean running = true;
    private static int selectedPort = 0; // 0..3
    private static boolean zoomView = false;

    // Sensor wrapper structure
    private static class PortSlot {
        String driverName = "NONE";
        String modeName = "";
        String readingText = "--";
        int rawValue = 0;
        boolean connected = false;
        long lastCheckTime = 0;
    }

    private static final PortSlot[] slots = new PortSlot[TOTAL_PORTS];

    public static void main(String[] args) {
        GraphicsLCD lcd = LocalEV3.get().getGraphicsLCD();
        lcd.setFont(Font.getSmallFont());

        for (int i = 0; i < TOTAL_PORTS; i++) {
            slots[i] = new PortSlot();
        }

        // Draw initial splash screen
        drawSplash(lcd, "Scanning sensor ports...");

        // ESCAPE key listener to terminate cleanly
        Button.ESCAPE.addKeyListener(new KeyListener() {
            @Override
            public void keyPressed(Key k) {
                if (zoomView) {
                    zoomView = false;
                } else {
                    running = false;
                }
            }

            @Override
            public void keyReleased(Key k) {
            }
        });

        long lastPollTime = 0;

        while (running) {
            long now = System.currentTimeMillis();

            // 1. Process navigation buttons
            if (Button.LEFT.isDown()) {
                selectedPort = (selectedPort + TOTAL_PORTS - 1) % TOTAL_PORTS;
                sleep(180);
            } else if (Button.RIGHT.isDown()) {
                selectedPort = (selectedPort + 1) % TOTAL_PORTS;
                sleep(180);
            } else if (Button.ENTER.isDown()) {
                if (!zoomView) {
                    zoomView = true;
                } else {
                    // In zoom view, ENTER triggers mode cycle on selected port
                    cyclePortMode(selectedPort);
                }
                sleep(250);
            }

            // 2. Poll hardware ports periodically (every 50ms)
            if (now - lastPollTime >= 50) {
                lastPollTime = now;
                pollAllPorts();
            }

            // 3. Render screen
            if (zoomView) {
                renderZoomView(lcd, selectedPort);
            } else {
                renderOverview(lcd);
            }

            sleep(30);
        }

        lcd.clear();
        lcd.refresh();
    }

    private static void pollAllPorts() {
        for (int i = 0; i < TOTAL_PORTS; i++) {
            PortSlot slot = slots[i];

            if (EV3NativeBridge.isLoaded()) {
                boolean conn = EV3NativeBridge.sensorConnected(i);
                slot.connected = conn;

                if (conn) {
                    String dname = EV3NativeBridge.sensorDriver(i);
                    slot.driverName = (dname != null && !dname.isEmpty()) ? cleanDriverName(dname) : "UART/ANALOG";
                    String mname = EV3NativeBridge.sensorMode(i);
                    slot.modeName = (mname != null) ? mname : "";

                    int[] values = new int[8];
                    int value = EV3NativeBridge.sensorRead(i, values) > 0 ? values[0] : 0;
                    slot.rawValue = value;
                    if (slot.driverName.contains("TOUCH")) {
                        slot.readingText = value != 0 ? "PRESSED [1]" : "RELEASED [0]";
                    } else if (slot.driverName.startsWith("EV3-")) {
                        slot.readingText = formatReading(slot.driverName, slot.modeName, (short) value);
                    } else {
                        slot.readingText = String.valueOf(value);
                    }
                } else {
                    slot.driverName = "EMPTY";
                    slot.modeName = "";
                    slot.readingText = "DISCONNECTED";
                    slot.rawValue = 0;
                }
            } else {
                slot.driverName = "EMULATED";
                slot.readingText = "N/A";
            }
        }
    }

    private static String cleanDriverName(String raw) {
        if (raw.contains("lego-ev3-color") || raw.contains("ev3-uart-29")) return "EV3-COLOR";
        if (raw.contains("lego-ev3-us") || raw.contains("ev3-uart-30")) return "EV3-ULTRASONIC";
        if (raw.contains("lego-ev3-gyro") || raw.contains("ev3-uart-32")) return "EV3-GYRO";
        if (raw.contains("lego-ev3-touch") || raw.contains("ev3-analog-XX")) return "EV3-TOUCH";
        if (raw.startsWith("lego-")) return raw.substring(5).toUpperCase();
        return raw.toUpperCase();
    }

    private static String formatReading(String driver, String mode, short val) {
        if (mode.equals("COL-COLOR")) {
            String[] colNames = {"NONE", "BLACK", "BLUE", "GREEN", "YELLOW", "RED", "WHITE", "BROWN"};
            if (val >= 0 && val < colNames.length) {
                return colNames[val] + " (" + val + ")";
            }
            return "VAL: " + val;
        } else if (driver.contains("ULTRASONIC")) {
            double cm = val / 10.0;
            return cm + " cm";
        } else if (driver.contains("GYRO")) {
            return val + " deg";
        }
        return String.valueOf(val);
    }

    private static void cyclePortMode(int port) {
        if (!EV3NativeBridge.isLoaded() || !slots[port].connected) return;
        String[] modes = EV3NativeBridge.sensorModes(port).trim().split("\\s+");
        int next = (java.util.Arrays.asList(modes).indexOf(slots[port].modeName) + 1) % modes.length;
        EV3NativeBridge.sensorSetMode(port, modes[next]);
    }

    /**
     * Render main 4-port overview screen (178 x 128 px).
     */
    private static void renderOverview(GraphicsLCD lcd) {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 178, 128, "EV3 Sensor Studio");

        // 4 Port Cards (y = 22, 44, 66, 88)
        for (int i = 0; i < TOTAL_PORTS; i++) {
            int y = 22 + (i * 22);
            PortSlot slot = slots[i];
            boolean isSel = (i == selectedPort);

            // Selection indicator
            if (isSel) {
                lcd.drawRect(4, y, 170, 20);
                lcd.drawString(">", 7, y + 5, 0);
            }

            // Port badge (e.g. [S1])
            lcd.drawString("[" + PORT_NAMES[i] + "]", 16, y + 5, 0);

            // Driver type & status
            if (slot.connected) {
                lcd.drawString(slot.driverName, 46, y + 5, 0);
                lcd.drawString(slot.readingText, 170, y + 5, GraphicsLCD.RIGHT);
            } else {
                lcd.drawString("---", 46, y + 5, 0);
                lcd.drawString("DISCONNECTED", 170, y + 5, GraphicsLCD.RIGHT);
            }

            if (i < 3) {
                lcd.drawLine(6, y + 21, 172, y + 21);
            }
        }

        // Bottom status / navigation bar
        lcd.drawLine(6, 112, 172, 112);
        lcd.drawString("L/R: Select | ENTER: Zoom | ESC: Exit", 89, 116, GraphicsLCD.HCENTER);

        lcd.refresh();
    }

    /**
     * Render single sensor deep zoom view.
     */
    private static void renderZoomView(GraphicsLCD lcd, int port) {
        lcd.clear();
        PortSlot slot = slots[port];
        lcd.drawBoxWithHeader(0, 0, 178, 128, "Port " + PORT_NAMES[port] + " Diagnostics");

        lcd.drawString("Device Driver : " + slot.driverName, 8, 25, 0);
        lcd.drawString("Hardware Mode : " + (slot.modeName.isEmpty() ? "DEFAULT" : slot.modeName), 8, 38, 0);
        lcd.drawString("Connection    : " + (slot.connected ? "ACTIVE [ONLINE]" : "DISCONNECTED"), 8, 51, 0);

        // Visual telemetry box
        lcd.drawRect(8, 66, 162, 28);
        lcd.drawString("CURRENT TELEMETRY VALUE:", 14, 70, 0);
        lcd.drawString(slot.readingText, 89, 81, GraphicsLCD.HCENTER);

        // Bottom hints
        lcd.drawLine(6, 102, 172, 102);
        lcd.drawString("ENTER: Cycle Sensor Mode", 8, 106, 0);
        lcd.drawString("ESC: Back to Port Overview", 8, 117, 0);

        lcd.refresh();
    }

    private static void drawSplash(GraphicsLCD lcd, String msg) {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 178, 128, "EV3 Sensor Studio");
        lcd.drawString(msg, 89, 60, GraphicsLCD.HCENTER);
        lcd.refresh();
    }

    private static void sleep(int ms) {
        try {
            Thread.sleep(ms);
        } catch (InterruptedException ignored) {
        }
    }
}
