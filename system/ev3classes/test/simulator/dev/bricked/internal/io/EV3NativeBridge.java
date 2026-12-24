package dev.bricked.internal.io;

import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.Queue;

/**
 * A simulated brick, used in place of the real class by run-samples.sh. It has four
 * motors, a touch sensor in S1, a color sensor in S3 and an infrared sensor in S4.
 *
 * sim.keys   buttons to press, "1000:enter 2500:left+800" = at 1000 ms, hold for 800 ms
 * sim.shots  times when the display is saved, "900 3000"
 * sim.out    prefix of the pictures
 * sim.swap   the infrared sensor is in S1 and the touch sensor in S4
 */
public final class EV3NativeBridge {
    public static final Throwable loadError = null;
    public static final int COAST = 0, BRAKE = 1, HOLD = 2;
    private static final String[][] MODES = {{"TOUCH"}, {}, {"COL-REFLECT", "COL-AMBIENT", "COL-COLOR", "REF-RAW", "RGB-RAW", "COL-CAL"},
        {"IR-PROX", "IR-SEEK", "IR-REMOTE", "IR-REM-A", "IR-S-ALT", "IR-CAL"}};
    private static final String[] DRIVERS = {"lego-ev3-touch", null, "lego-ev3-color", "lego-ev3-ir"};
    private static final long START = System.nanoTime();

    private static final Motor[] motors = {new Motor(), new Motor(), new Motor(), new Motor()};
    private static final int[] mode = new int[4];
    private static final byte[] screen = new byte[128 * 24];
    private static final Queue<Integer> events = new ArrayDeque<Integer>();
    private static int pressed, flushes;

    private EV3NativeBridge() {}

    static {
        if (Boolean.getBoolean("sim.swap")) {
            String[] m = MODES[0]; MODES[0] = MODES[3]; MODES[3] = m;
            String d = DRIVERS[0]; DRIVERS[0] = DRIVERS[3]; DRIVERS[3] = d;
        }
        thread("keys", new Runnable() { public void run() { pressKeys(); } });
        thread("shots", new Runnable() { public void run() { takeShots(); } });
        Runtime.getRuntime().addShutdownHook(new Thread() {
            @Override
            public void run() {
                StringBuilder text = new StringBuilder("SIM end " + ms() + " ms, pictures " + flushes + ", motors");
                for (Motor m : motors) text.append(' ').append(m.position()).append(m.running() ? " RUNNING" : "");
                System.out.println(text);
            }
        });
    }

    private static void thread(String name, Runnable work) {
        Thread t = new Thread(work, name);
        t.setDaemon(true);
        t.start();
    }

    private static long ms() { return (System.nanoTime() - START) / 1000000; }

    private static void sleepUntil(long time) {
        try { Thread.sleep(Math.max(0, time - ms())); } catch (InterruptedException e) { throw new RuntimeException(e); }
    }

    private static void pressKeys() {
        for (String key : System.getProperty("sim.keys", "").trim().split("\\s+")) {
            if (key.isEmpty()) return;
            String[] part = key.split("[:+]");
            int bit = 1 << Arrays.asList("up", "enter", "down", "right", "left", "esc").indexOf(part[1]);
            sleepUntil(Long.parseLong(part[0]));
            press(bit, true);
            sleepUntil(ms() + (part.length > 2 ? Long.parseLong(part[2]) : 60));
            press(bit, false);
        }
    }

    private static void press(int bit, boolean down) {
        synchronized (events) {
            pressed = down ? pressed | bit : pressed & ~bit;
            events.add(down ? bit : bit << 8);
            events.notifyAll();
        }
    }

    private static void takeShots() {
        int n = 0;
        for (String time : System.getProperty("sim.shots", "").trim().split("\\s+")) {
            if (time.isEmpty()) return;
            sleepUntil(Long.parseLong(time));
            BufferedImage image = new BufferedImage(178 * 2, 128 * 2, BufferedImage.TYPE_BYTE_BINARY);
            synchronized (screen) {
                for (int y = 0; y < 256; y++)
                    for (int x = 0; x < 356; x++)
                        if ((screen[y / 2 * 24 + x / 16] >> (x / 2 % 8) & 1) == 0) image.setRGB(x, y, 0xffffff);
            }
            try {
                javax.imageio.ImageIO.write(image, "png", new File(System.getProperty("sim.out", "screen") + "-" + ++n + ".png"));
            } catch (java.io.IOException e) {
                throw new RuntimeException(e);
            }
        }
    }

    /** Moves with the exact speed, without any ramp. */
    private static class Motor {
        double position;
        int speed, target;
        boolean toTarget;
        long since = System.nanoTime();

        synchronized void update() {
            long now = System.nanoTime();
            position += speed * (now - since) / 1e9;
            since = now;
            if (toTarget && speed != 0 && (speed > 0 ? position >= target : position <= target)) {
                position = target;
                speed = 0;
                notifyAll();
            }
        }
        synchronized int position() { update(); return (int) Math.round(position); }
        synchronized boolean running() { update(); return speed != 0; }
        synchronized void run(int newSpeed, boolean to, int newTarget) {
            update();
            speed = newSpeed; toTarget = to; target = newTarget;
            notifyAll();
        }
    }

    public static boolean isLoaded() { return true; }
    public static String lastError() { return ""; }

    public static boolean lcdInit() { return true; }
    public static void lcdFlush(byte[] buffer, int from, int to) {
        synchronized (screen) {
            System.arraycopy(buffer, from * 24, screen, from * 24, (to - from + 1) * 24);
            flushes++;
        }
    }

    public static boolean motorConnected(int port) { return true; }
    public static String motorDriver(int port) { return "lego-ev3-l-motor"; }
    public static int motorGetTacho(int port) { return motors[port].position(); }
    public static void motorGetAllTacho(int[] out) { for (int i = 0; i < 4; i++) out[i] = motors[i].position(); }
    public static int motorGetSpeed(int port) { return motors[port].running() ? motors[port].speed : 0; }
    public static int motorGetMaxSpeed(int port) { return 1050; }
    public static boolean motorIsRunning(int port) { return motors[port].running(); }
    public static boolean motorIsStalled(int port) { return false; }
    public static boolean motorSetPwm(int port, int duty) { motors[port].run(duty * 10, false, 0); return true; }
    public static boolean motorStop(int port, int action) { motors[port].run(0, false, 0); return true; }
    public static boolean motorResetPosition(int port) { motors[port].run(0, false, 0); motors[port].position = 0; return true; }
    public static boolean motorSetRamp(int port, int up, int down) { return true; }
    public static boolean motorRunForever(int port, int speed) { motors[port].run(speed, false, 0); return true; }
    public static boolean motorRunTo(int port, int speed, int target, int action) {
        Motor m = motors[port];
        m.run(target > m.position() ? speed : target < m.position() ? -speed : 0, true, target);
        return true;
    }
    public static boolean motorWait(int port, int timeout) {
        long end = ms() + timeout;
        while (motors[port].running()) {
            if (timeout > 0 && ms() >= end) return false;
            sleepUntil(ms() + 2);
        }
        return true;
    }

    public static boolean sensorConnected(int port) { return DRIVERS[port] != null; }
    public static String sensorDriver(int port) { return DRIVERS[port]; }
    public static String sensorModes(int port) { return String.join(" ", MODES[port]); }
    public static String sensorMode(int port) { return MODES[port].length == 0 ? null : MODES[port][mode[port]]; }
    public static boolean sensorSetMode(int port, String name) {
        int i = Arrays.asList(MODES[port]).indexOf(name);
        if (i >= 0) mode[port] = i;
        return i >= 0;
    }
    public static int sensorRead(int port, int[] out) {
        int[] v = read(port, ms() / 1000.0);
        int n = Math.min(v.length, out.length);
        System.arraycopy(v, 0, out, 0, n);
        return n;
    }
    private static int[] read(int port, double t) {
        String name = String.valueOf(sensorMode(port));
        if (name.equals("TOUCH")) return new int[] {(int) t % 2};
        if (name.equals("COL-REFLECT")) return new int[] {(int) (35 + 25 * Math.sin(t * 2))};
        if (name.equals("COL-COLOR")) return new int[] {(int) t % 8};
        if (name.equals("RGB-RAW")) return new int[] {100, 200, 300};
        if (name.equals("IR-PROX")) return new int[] {t % 3 < 0.5 ? 12 : 60};            // sometimes an obstacle
        if (name.equals("IR-SEEK")) return new int[] {(int) (20 * Math.sin(t)), 40, 0, -128, 0, -128, 0, -128};
        if (name.equals("IR-REMOTE")) return new int[] {new int[] {5, 1, 5, 4, 0, 8}[(int) t % 6], 0, 0, 0};
        return new int[port == 1 ? 0 : 4];
    }
    public static float sensorFloat(int port, int index) { return read(port, ms() / 1000.0)[index]; }
    public static String sensorUnits(int port) { return port == 2 && mode[2] < 2 || port == 3 && mode[3] == 0 ? "pct" : null; }
    public static String portStatus(int port) { return "ok"; }
    public static String portMode(int port) { return "auto"; }
    public static boolean portSetMode(int port, String name) { return true; }
    public static int i2cTransaction(int port, int address, byte[] w, int wo, int wl, byte[] r, int ro, int rl) { return 19; }

    public static int uartOpen(int port) { return -19; }
    public static int uartSetSpeed(int fd, int baud) { return 19; }
    public static int uartRead(int fd, byte[] buffer, int offset, int length) { return -19; }
    public static int uartWrite(int fd, byte[] buffer, int offset, int length) { return -19; }
    public static void uartClose(int fd) {}

    public static int buttons() { synchronized (events) { return pressed; } }
    public static int buttonWait(int timeout) {
        synchronized (events) {
            if (events.isEmpty() && timeout > 0) {
                try { events.wait(timeout); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
            }
            Integer event = events.poll();
            return event == null ? 0 : event;
        }
    }
    public static void ledSet(int left, int right) {}
    public static void ledTrigger(String trigger) {}
    public static int batteryGetMilliVolt() { return 8000; }
    public static int batteryGetMilliAmp() { return 150; }

    public static void soundStartTone(int frequency, int duration, int volume) {}
    public static String soundStartFile(String path) { return null; }
    public static boolean soundIsPlaying() { return false; }
    public static boolean soundWait(int timeout) { return true; }
    public static void soundStop() {}
    public static void soundSetVolume(int volume) {}
    public static int soundGetVolume() { return 50; }

    public static byte[] netCall(byte[] request) {
        return "net.ip\t10.0.1.1\nhost.name\tev3\n".getBytes(StandardCharsets.UTF_8);
    }
    public static void watchdogArm(int timeout) {}
    public static void watchdogPet() {}
    public static void emergencyStopAll() { for (int i = 0; i < 4; i++) motorStop(i, BRAKE); }
}
