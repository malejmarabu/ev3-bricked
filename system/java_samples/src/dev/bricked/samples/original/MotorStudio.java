package dev.bricked.samples.original;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.Key;
import dev.bricked.hardware.KeyListener;
import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.hardware.port.MotorPort;
import dev.bricked.hardware.port.Port;
import dev.bricked.hardware.AdvancedLED;

/**
 * EV3 Motor Studio PRO
 * Advanced diagnostic and control tool for EV3 motors (uses enhanced GraphicsLCD and AdvancedLED API).
 * <p>
 * Controls:
 * - ENTER: Toggle mode (Pair A+B -> Pair C+D -> Individual A/B/C/D -> Overview & Reset)
 * - UP / DOWN: Drive forward / backward (in Overview mode, resets tachometers)
 * - LEFT / RIGHT: Decrease / increase speed (real-time during drive!)
 * - ESCAPE: Clean application exit
 */
public class MotorStudio {

    // Application modes
    private static final int MODE_PAIR_AB = 0;
    private static final int MODE_PAIR_CD = 1;
    private static final int MODE_SINGLE_A = 2;
    private static final int MODE_SINGLE_B = 3;
    private static final int MODE_SINGLE_C = 4;
    private static final int MODE_SINGLE_D = 5;
    private static final int MODE_OVERVIEW = 6;
    private static final int TOTAL_MODES = 7;

    // State variables
    private static volatile boolean running = true;
    private static int currentMode = MODE_PAIR_AB;
    private static int speed = 360; // deg/s
    private static final int MIN_SPEED = 50;
    private static final int MAX_SPEED = 900;

    // States for LED optimization
    private enum DriveState {IDLE, FORWARD, BACKWARD, SWITCHING}

    private static DriveState lastLedState = null;

    // Array of 4 motors (0=A, 1=B, 2=C, 3=D)
    private static EV3LargeRegulatedMotor[] motors = new EV3LargeRegulatedMotor[4];
    private static final String[] MOTOR_NAMES = {"A", "B", "C", "D"};

    public static void main(String[] args) {
        GraphicsLCD lcd = LocalEV3.get().getGraphicsLCD();
        AdvancedLED led = (AdvancedLED) LocalEV3.get().getLED();

        // Small font (6x8 px) for crisp layout without overlap
        lcd.setFont(Font.getSmallFont());

        // Splash screen during hardware initialization
        drawSplash(lcd, "Initializing motors...");
        motors[0] = initMotor(MotorPort.A);
        motors[1] = initMotor(MotorPort.B);
        motors[2] = initMotor(MotorPort.C);
        motors[3] = initMotor(MotorPort.D);

        // Listener for immediate exit via ESCAPE button
        Button.ESCAPE.addKeyListener(new KeyListener() {
            @Override
            public void keyPressed(Key k) {
                running = false;
            }

            @Override
            public void keyReleased(Key k) {
            }
        });

        long lastSpeedChangeTime = 0;

        while (running) {
            long now = System.currentTimeMillis();

            // 1. Process ENTER button (toggle modes)
            if (Button.ENTER.isDown()) {
                stopAllMotors();
                currentMode = (currentMode + 1) % TOTAL_MODES;
                updateLED(led, DriveState.SWITCHING);
                sleep(220); // Debounce
            }

            // 2. Process speed adjustment (LEFT / RIGHT)
            if (Button.LEFT.isDown() && (now - lastSpeedChangeTime > 110)) {
                speed = Math.max(MIN_SPEED, speed - 50);
                applySpeedToActive();
                lastSpeedChangeTime = now;
            } else if (Button.RIGHT.isDown() && (now - lastSpeedChangeTime > 110)) {
                speed = Math.min(MAX_SPEED, speed + 50);
                applySpeedToActive();
                lastSpeedChangeTime = now;
            }

            // 3. Process movement or actions (UP / DOWN)
            DriveState currentState = DriveState.IDLE;

            if (currentMode == MODE_OVERVIEW) {
                // In Overview mode, UP or DOWN resets all tachometers
                if (Button.UP.isDown() || Button.DOWN.isDown()) {
                    resetAllTachos();
                    updateLED(led, DriveState.SWITCHING);
                    sleep(200);
                }
            } else {
                // Drive active motors
                if (Button.UP.isDown()) {
                    applySpeedToActive();
                    driveActive(true);
                    currentState = DriveState.FORWARD;
                } else if (Button.DOWN.isDown()) {
                    applySpeedToActive();
                    driveActive(false);
                    currentState = DriveState.BACKWARD;
                } else {
                    stopAllMotors();
                    currentState = DriveState.IDLE;
                }
            }

            // Update LED on state changes
            updateLED(led, currentState);

            // 4. Render user interface
            renderUI(lcd, currentState);

            sleep(40);
        }

        // Clean up on exit
        stopAllMotors();
        for (int i = 0; i < 4; i++) {
            if (motors[i] != null) {
                try {
                    motors[i].close();
                } catch (Exception ignored) {
                }
            }
        }
        led.stopBlink();
        led.off();
        lcd.clear();
        lcd.refresh();
    }

    /**
     * Render main screen (178 x 128 px).
     */
    private static void renderUI(GraphicsLCD lcd, DriveState state) {
        lcd.clear();

        // Header frame (y = 0..16)
        lcd.drawBoxWithHeader(0, 0, 178, 128, getHeaderTitle());

        // Status indicator in top right
        String stateBadge = getStateText(state);

        if (currentMode == MODE_OVERVIEW) {
            renderOverviewScreen(lcd);
        } else {
            renderControlScreen(lcd, stateBadge);
        }

        lcd.refresh();
    }

    /**
     * Screen for controlling motor pairs or individual motors.
     */
    private static void renderControlScreen(GraphicsLCD lcd, String stateBadge) {
        // Line 1 (y = 20): Mode and runtime status
        lcd.drawString("Mode: " + getModeShortName(), 8, 20, 0);
        lcd.drawString("[" + stateBadge + "]", 170, 20, GraphicsLCD.RIGHT);

        // Separator line (y = 31)
        lcd.drawLine(6, 31, 172, 31);

        // Line 2 (y = 35): Speed in deg/s and RPM
        int rpm = (speed * 60) / 360;
        lcd.drawString("Speed: " + speed + " deg/s", 8, 35, 0);
        lcd.drawString(rpm + " RPM", 170, 35, GraphicsLCD.RIGHT);

        // Progress bar (y = 47, height = 10)
        int pct = (int) (((double) speed / MAX_SPEED) * 100);
        lcd.drawProgressBar(8, 47, 162, 10, pct);

        // Separator line (y = 62)
        lcd.drawLine(6, 62, 172, 62);

        // Line 3 & 4 (y = 67 and y = 79): Telemetry
        int[] activeIdx = getActiveMotorIndices();
        if (activeIdx.length == 2) {
            drawMotorRow(lcd, activeIdx[0], 67);
            drawMotorRow(lcd, activeIdx[1], 79);
        } else {
            drawMotorRow(lcd, activeIdx[0], 67);
            int deg = (motors[activeIdx[0]] != null) ? motors[activeIdx[0]].getTachoCount() : 0;
            double rotations = Math.round((deg / 360.0) * 10.0) / 10.0;
            lcd.drawString("Total turns: " + rotations + " rot.", 8, 79, 0);
        }

        // Bottom hint bar (y = 92..124)
        lcd.drawLine(6, 92, 172, 92);
        lcd.drawString("ENTER: Mode (" + (currentMode + 1) + "/" + TOTAL_MODES + ")", 8, 96, 0);
        lcd.drawString("UP/DN: Drive | L/R: Speed", 8, 107, 0);
        lcd.drawString("ESC: Exit program", 8, 117, 0);
    }

    /**
     * Overview screen of all 4 motor ports with reset capability.
     */
    private static void renderOverviewScreen(GraphicsLCD lcd) {
        lcd.drawString("ALL PORTS OVERVIEW", 8, 20, 0);
        lcd.drawLine(6, 31, 172, 31);

        // Display all 4 motors (y = 35, 48, 61, 74)
        for (int i = 0; i < 4; i++) {
            drawMotorRow(lcd, i, 35 + (i * 13));
        }

        lcd.drawLine(6, 92, 172, 92);
        lcd.drawString("UP/DN: Reset tachometers", 8, 98, 0);
        lcd.drawString("ENTER: Back to control", 8, 111, 0);
    }

    /**
     * Render a single motor status row.
     */
    private static void drawMotorRow(GraphicsLCD lcd, int motorIndex, int y) {
        EV3LargeRegulatedMotor m = motors[motorIndex];
        String name = "Motor " + MOTOR_NAMES[motorIndex] + ":";
        lcd.drawString(name, 8, y, 0);

        if (m == null) {
            lcd.drawString("DISCONNECTED", 170, y, GraphicsLCD.RIGHT);
        } else {
            String status = m.isMoving() ? "RUN" : "OK";
            String info = m.getTachoCount() + " deg [" + status + "]";
            lcd.drawString(info, 170, y, GraphicsLCD.RIGHT);
        }
    }

    // --- Helper logic and hardware methods ---

    private static int[] getActiveMotorIndices() {
        switch (currentMode) {
            case MODE_PAIR_AB:
                return new int[]{0, 1};
            case MODE_PAIR_CD:
                return new int[]{2, 3};
            case MODE_SINGLE_A:
                return new int[]{0};
            case MODE_SINGLE_B:
                return new int[]{1};
            case MODE_SINGLE_C:
                return new int[]{2};
            case MODE_SINGLE_D:
                return new int[]{3};
            default:
                return new int[]{};
        }
    }

    private static String getHeaderTitle() {
        if (currentMode == MODE_OVERVIEW) return "EV3 Diagnostics";
        return "EV3 Motor Studio";
    }

    private static String getModeShortName() {
        switch (currentMode) {
            case MODE_PAIR_AB:
                return "Pair A + B";
            case MODE_PAIR_CD:
                return "Pair C + D";
            case MODE_SINGLE_A:
                return "Port A only";
            case MODE_SINGLE_B:
                return "Port B only";
            case MODE_SINGLE_C:
                return "Port C only";
            case MODE_SINGLE_D:
                return "Port D only";
            default:
                return "Overview";
        }
    }

    private static String getStateText(DriveState state) {
        switch (state) {
            case FORWARD:
                return "FWD";
            case BACKWARD:
                return "REV";
            default:
                return "STOP";
        }
    }

    private static void applySpeedToActive() {
        for (int idx : getActiveMotorIndices()) {
            if (motors[idx] != null) {
                motors[idx].setSpeed(speed);
            }
        }
    }

    private static void driveActive(boolean forward) {
        for (int idx : getActiveMotorIndices()) {
            if (motors[idx] != null) {
                if (forward) motors[idx].forward();
                else motors[idx].backward();
            }
        }
    }

    private static void stopAllMotors() {
        for (EV3LargeRegulatedMotor m : motors) {
            if (m != null && m.isMoving()) {
                m.stop(true);
            }
        }
    }

    private static void resetAllTachos() {
        for (EV3LargeRegulatedMotor m : motors) {
            if (m != null) {
                m.resetTachoCount();
            }
        }
    }

    /**
     * AdvancedLED management - updates state when needed.
     */
    private static void updateLED(AdvancedLED led, DriveState newState) {
        if (newState == lastLedState) return;
        lastLedState = newState;

        led.stopBlink();
        switch (newState) {
            case FORWARD:
                led.setBoth(AdvancedLED.GREEN);
                break;
            case BACKWARD:
                led.setBoth(AdvancedLED.RED);
                break;
            case SWITCHING:
                led.blink(AdvancedLED.ORANGE, AdvancedLED.ORANGE, 150);
                break;
            case IDLE:
            default:
                led.setBoth(AdvancedLED.ORANGE);
                break;
        }
    }

    private static void drawSplash(GraphicsLCD lcd, String msg) {
        lcd.clear();
        lcd.drawBoxWithHeader(0, 0, 178, 128, "EV3 Motor Studio");
        lcd.drawString(msg, 89, 60, GraphicsLCD.HCENTER);
        lcd.refresh();
    }

    private static EV3LargeRegulatedMotor initMotor(Port port) {
        try {
            return new EV3LargeRegulatedMotor(port);
        } catch (Throwable t) {
            System.err.println("Failed to init motor on port " + port.getName() + ": " + t);
            t.printStackTrace();
            return null;
        }
    }

    private static void sleep(int ms) {
        try {
            Thread.sleep(ms);
        } catch (InterruptedException ignored) {
        }
    }
}
