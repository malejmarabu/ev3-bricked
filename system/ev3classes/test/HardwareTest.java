import java.io.File;
import java.io.FileOutputStream;
import java.io.FileWriter;
import java.nio.file.Files;
import java.nio.file.Paths;

import dev.bricked.Network;
import dev.bricked.hardware.Bluetooth;
import dev.bricked.hardware.Button;
import dev.bricked.hardware.DeviceException;
import dev.bricked.hardware.Key;
import dev.bricked.hardware.KeyListener;
import dev.bricked.hardware.SafetySupervisor;
import dev.bricked.hardware.Sound;
import dev.bricked.hardware.device.DeviceIdentifier;
import dev.bricked.hardware.ev3.LocalEV3;
import dev.bricked.hardware.lcd.Image;
import dev.bricked.hardware.lcd.LCD;
import dev.bricked.hardware.motor.EV3LargeRegulatedMotor;
import dev.bricked.hardware.motor.Motor;
import dev.bricked.hardware.port.I2CException;
import dev.bricked.hardware.port.MotorPort;
import dev.bricked.hardware.port.PortInfo;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3ColorSensor;
import dev.bricked.hardware.sensor.EV3TouchSensor;
import dev.bricked.hardware.sensor.I2CSensor;
import dev.bricked.hardware.sensor.NXTTouchSensor;
import dev.bricked.remote.nxt.NXTConnection;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.robotics.RegulatedMotorListener;
import dev.bricked.robotics.SampleProvider;

/** Uses the simulated brick, see run-qemu.sh. */
public class HardwareTest {
    static final String MOCK = "/sys/devices/platform/mock-ev3/";
    static int failures;

    static void check(boolean ok, String text) {
        System.out.println((ok ? "ok    " : "FAIL  ") + text);
        if (!ok) failures++;
    }

    static void write(String file, String text) throws Exception {
        try (FileWriter w = new FileWriter(file)) { w.write(text); }
    }

    static void mock(String name, String value) throws Exception {
        write(MOCK + name, value);
    }

    /** Presses a button after a moment, for 60 ms. */
    static void pressSoon(final int key) {
        Thread t = new Thread() {
            public void run() {
                try { Thread.sleep(150); write("/tmp/keys", key + "\n"); } catch (Exception e) { e.printStackTrace(); }
            }
        };
        t.setDaemon(true);
        t.start();
    }

    static long ms() { return System.nanoTime() / 1000000; }

    public static void main(String[] args) throws Exception {
        // missing devices say what is wrong
        mock("adc_mv", "2 2500"); mock("adc_mv", "0 5000"); mock("adc_mv", "1 0");
        Thread.sleep(1500);
        try {
            Motor.D.forward();
            check(false, "a missing motor must be reported");
        } catch (DeviceException e) {
            check(e.getMessage().contains("motor D"), "missing motor: " + e.getMessage());
        }
        Motor.A.close(); // the class Motor opens all four ports
        EV3TouchSensor missing = new EV3TouchSensor(SensorPort.S3);
        long t = ms();
        try {
            missing.isPressed();
            check(false, "a missing sensor must be reported");
        } catch (DeviceException e) {
            check(e.getMessage().contains("S3"), "missing sensor: " + e.getMessage() + " (" + (ms() - t) + " ms)");
        }
        missing.close();
        try {
            new EV3ColorSensor(SensorPort.S3);
            check(false, "a missing color sensor must be reported");
        } catch (DeviceException e) {
            check(e.getMessage().contains("S3"), "missing color sensor: " + e.getMessage());
        }

        mock("adc_mv", "2 500"); mock("adc_mv", "0 417"); mock("adc_mv", "1 0");
        PortInfo info = null;
        info = new PortInfo("S1");
        for (int i = 0; i < 100 && !(info.isConnected()); i++) Thread.sleep(50);
        check("lego-ev3-touch".equals(info.getDriver()), "sensor on S1: " + info.getDriver() + " " + info.getMode() + " " + info);
        DeviceIdentifier id = new DeviceIdentifier(SensorPort.S1);
        String signature = id.getDeviceSignature(false);
        id.close();
        check(signature.contains("EV3_TOUCH"), "signature " + signature);

        EV3TouchSensor touch = new EV3TouchSensor(SensorPort.S1);
        SampleProvider mode = touch.getTouchMode();
        float[] sample = new float[mode.sampleSize()];
        check(!touch.isPressed(), "touch sensor released");
        mock("adc_mv", "1 4000");
        for (int i = 0; i < 100 && !touch.isPressed(); i++) Thread.sleep(50);
        mode.fetchSample(sample, 0);
        check(touch.isPressed() && sample[0] == 1f, "touch sensor pressed: " + sample[0] + ", " + info.getDriver() + " " + info);
        t = System.nanoTime();
        for (int i = 0; i < 1000; i++) touch.isPressed();
        System.out.println("INFO  touch " + (System.nanoTime() - t) / 1000000 + " us");
        touch.close();

        // a raw voltage: pin 1 has 417 mV, which the NXT sensor means as pressed
        NXTTouchSensor nxt = new NXTTouchSensor(SensorPort.S1);
        mode = nxt.getTouchMode();
        mode.fetchSample(sample, 0);
        check(sample[0] == 1f, "NXT touch sensor: " + sample[0]);
        nxt.close();
        check(new String(Files.readAllBytes(Paths.get("/sys/class/lego-port/port0/mode"))).contains("auto")
                || new File("/sys/class/lego-port/port1").exists(), "the port is automatic again");

        I2CSensor i2c = new I2CSensor(SensorPort.S1);
        try {
            i2c.getData(0, new byte[1], 1);
            check(false, "a missing I2C sensor must be reported");
        } catch (I2CException e) {
            check(true, "missing I2C sensor: " + e.getMessage());
        }
        i2c.close();

        motors();
        commonApi();
        buttons();
        soundAndDisplay();

        check(Network.getStatus().containsKey("net.ip"), "network status, address " + Network.getAddress());
        try {
            Network.call("wifi", "nonsense");
            check(false, "a bad command must fail");
        } catch (DeviceException e) {
            check(true, "bad network command: " + e.getMessage());
        }
        System.out.println("INFO  battery " + LocalEV3.get().getPower().getVoltage() + " V (not simulated)");

        // the other side of the line is keys.py, it sends everything back
        NXTConnection line = Bluetooth.getNXTCommConnector().waitForConnection(5000, NXTConnection.PACKET);
        check(line != null, "Bluetooth serial line");
        byte[] data = new byte[20];
        check(line.read(data, 20, false) == 0, "nothing to read yet");
        line.write("Hello".getBytes(), 5);
        int count = line.read(data, 20);
        check(new String(data, 0, count).equals("Hello"), "echo over the line");
        line.close();
        try (dev.bricked.Connection serial = dev.bricked.Bluetooth.openSerial()) {
            serial.send("Ahoj \u017elu\u0165ou\u010dk\u00fd \ud83e\udd16");
            String echo = serial.receive(3000);
            check("Ahoj \u017elu\u0165ou\u010dk\u00fd \ud83e\udd16".equals(echo), "a message over the line: " + echo);
        }
        System.out.println("RESULT " + failures + " failures");
        System.exit(failures == 0 ? 0 : 1);
    }

    /** The classes of dev.bricked, the same as in Python and C++. */
    static void commonApi() throws Exception {
        dev.bricked.Motor motor = new dev.bricked.Motor(dev.bricked.Port.A);
        motor.resetPosition();
        motor.runAngle(180, 500);
        check(Math.abs(motor.getPosition() - 180) <= 3, "runAngle(180): " + motor.getPosition());
        check(motor.isHolding() && motor.getName().startsWith("lego-"), motor.getName() + " holds");
        motor.runTime(500, 300, dev.bricked.Stop.COAST, false);
        check(motor.isRunning(), "runTime without waiting");
        check(!motor.await(50) && motor.await(5000), "await");
        motor.runTime(300, 300, dev.bricked.Stop.COAST, false);
        check(!dev.bricked.Motor.awaitAllStopped(50, motor) && dev.bricked.Motor.awaitAllStopped(5000, motor), "awaitAllStopped");
        final java.util.concurrent.atomic.AtomicInteger stops = new java.util.concurrent.atomic.AtomicInteger();
        motor.onStop(position -> { if (stops.incrementAndGet() == 1) throw new IllegalStateException("a test of an error in a callback"); });
        for (int i = 0; i < 3; i++) motor.runTime(100, 300);
        for (int i = 0; i < 60 && stops.get() < 3; i++) Thread.sleep(50);
        check(stops.get() == 3, "onStop " + stops.get() + " times");
        try {
            new dev.bricked.Motor(dev.bricked.Port.D);
            check(false, "a missing motor must be reported");
        } catch (DeviceException e) {
            check(e.getMessage().contains("motor D"), "missing motor: " + e.getMessage());
        }
        dev.bricked.TouchSensor touch = new dev.bricked.TouchSensor(dev.bricked.Port.S1);
        check(touch.getValues().length == 1 && touch.getModes().length > 0, "touch sensor " + touch.getName() + ", pressed " + touch.isPressed());
        check(touch.getFloatValue() == touch.getValue() && touch.getUnits().isEmpty(), "float value");
        try {
            touch.getValue(8);
            check(false, "a value that does not exist must be reported");
        } catch (DeviceException e) {
            check(true, "wrong value: " + e.getMessage());
        }
        check(!dev.bricked.Buttons.isPressed(dev.bricked.Button.ENTER), "Enter is not pressed");
        check(dev.bricked.Battery.getVoltageMv() >= 0, "battery, rechargeable " + dev.bricked.Battery.isRechargeable());
        dev.bricked.Display.clear();
        dev.bricked.Display.text(0, 0, "Hello");
        dev.bricked.Display.update();
        check(dev.bricked.Buttons.getPressed().isEmpty() && dev.bricked.Buttons.await(20) == null, "no button");

        // the port opens with the first call
        check(Network.accept(5001, 1) == null, "nobody connects");
        try (dev.bricked.Connection there = Network.connect("127.0.0.1", 5001); dev.bricked.Connection here = Network.accept(5001, 1000)) {
            there.send("one");
            there.send("");
            check("one".equals(here.receive(1000)) && "".equals(here.receive(1000)) && here.receive(50) == null, "messages");
            there.close();
            try {
                here.receive(1000);
                check(false, "the end of a connection must be reported");
            } catch (DeviceException e) {
                check(!here.isOpen(), "end: " + e.getMessage());
            }
        }
        try {
            Network.connect("127.0.0.1", 5999);
            check(false, "a missing server must be reported");
        } catch (DeviceException e) {
            check(true, "no server: " + e.getMessage());
        }
    }

    static void motors() throws Exception {
        EV3LargeRegulatedMotor a = new EV3LargeRegulatedMotor(MotorPort.A);
        a.setSpeed(500);
        int start = a.getTachoCount();
        long t = ms();
        a.rotate(360);
        t = ms() - t;
        Thread.sleep(300);
        check(Math.abs(a.getTachoCount() - start - 360) <= 5, "rotate(360) moved by " + (a.getTachoCount() - start) + " in " + t + " ms");

        a.setSpeed(400);
        a.forward();
        Thread.sleep(800);
        check(a.isMoving() && Math.abs(a.getRotationSpeed() - 400) < 80, "forward, speed " + a.getRotationSpeed());
        a.setSpeed(200);
        Thread.sleep(800);
        check(Math.abs(a.getRotationSpeed() - 200) < 60, "setSpeed while running, speed " + a.getRotationSpeed());
        a.stop();
        check(!a.isMoving() && a.getRotationSpeed() < 100, "stopped");

        final StringBuffer log = new StringBuffer();
        a.addListener(new RegulatedMotorListener() {
            public void rotationStarted(RegulatedMotor m, int tacho, boolean stalled, long time) { log.append('+'); }
            public void rotationStopped(RegulatedMotor m, int tacho, boolean stalled, long time) { log.append(stalled ? '!' : '-'); }
        });
        a.rotate(90);
        a.rotate(-90, true);
        for (int i = 0; i < 60 && log.length() < 4; i++) Thread.sleep(50);
        check(log.toString().equals("+-+-"), "listener " + log);

        mock("blocked", "1");
        t = ms();
        a.rotate(720);
        t = ms() - t;
        mock("blocked", "0");
        check(t < 5000 && a.isStalled(), "a blocked motor gives up after " + t + " ms, listener " + log);
        a.removeListener();

        // both commands wait for the end of the block; D is not connected, so use one motor
        a.synchronizeWith(new RegulatedMotor[0]);
        start = a.getTachoCount();
        a.startSynchronization();
        a.rotate(90);
        boolean early = a.isMoving();
        a.endSynchronization();
        a.waitComplete();
        Thread.sleep(200);
        check(!early && Math.abs(a.getTachoCount() - start - 90) <= 5, "synchronized start, moved by " + (a.getTachoCount() - start));

        a.setSpeed(300);
        a.forward();
        SafetySupervisor.enableWatchdog(300);
        Thread.sleep(900);
        check(!a.isMoving(), "the watchdog stopped the motor");

        long n = System.nanoTime();
        for (int i = 0; i < 1000; i++) a.getTachoCount();
        System.out.println("INFO  position " + (System.nanoTime() - n) / 1000000 + " us");
        a.close();
    }

    static void buttons() throws Exception {
        Button.discardEvents();
        pressSoon(28);
        long t = ms();
        int id = Button.waitForAnyPress(5000);
        check(id == Button.ID_ENTER, "waitForAnyPress " + id + " after " + (ms() - t) + " ms, now " + Button.getButtons());
        id = Button.waitForAnyEvent(2000);
        check(id == Button.ID_ENTER << 8, "release " + id);
        t = ms();
        id = Button.waitForAnyPress(300);
        check(id == 0 && ms() - t >= 295 && ms() - t < 600, "timeout after " + (ms() - t) + " ms");
        final StringBuffer log = new StringBuffer();
        Button.UP.addKeyListener(new KeyListener() {
            public void keyPressed(Key k) { log.append('+'); }
            public void keyReleased(Key k) { log.append('-'); }
        });
        Thread.sleep(100);
        pressSoon(103);
        Button.UP.waitForPressAndRelease();
        Thread.sleep(300);
        check(log.toString().equals("+-"), "key listener " + log);
    }

    static void soundAndDisplay() throws Exception {
        Sound.setVolume(60);
        check(Sound.getVolume() == 60, "volume " + Sound.getVolume());
        long t = ms();
        Sound.playTone(440, 200);
        check(ms() - t < 400, "tone took " + (ms() - t) + " ms");
        byte[] wave = new byte[8000];
        for (int i = 0; i < wave.length; i++) wave[i] = (byte) (128 + 60 * Math.sin(i * 0.3));
        t = ms();
        int played = Sound.playSample(wave, 0, wave.length, 8000, 50);
        t = ms() - t;
        check(played == wave.length && t > 900 && t < 1900 && Sound.getVolume() == 60, "1 s of samples took " + t + " ms");
        try (FileOutputStream out = new FileOutputStream("/tmp/bad.wav")) { out.write(new byte[100]); }
        check(Sound.playSample(new File("/tmp/bad.wav")) < 0, "a bad file is refused");
        check(Sound.playSample(new File("/tmp/none.wav")) < 0, "a missing file is refused");
        Sound.playNote(Sound.PIANO, 440, 300);

        LCD.clear();
        LCD.drawString("Hello", 0, 0);
        LCD.refresh();
        int black = 0;
        byte[] shown = LCD.getHWDisplay();
        for (byte b : shown) black += Integer.bitCount(b & 0xff);
        check(black > 30, "display has " + black + " black points");
        // a copy to the right over itself goes backwards
        byte[] row = {(byte) 0xB5, 0x2C, 0x6A, 0};
        int before = row[0] & 0xff | (row[1] & 0xff) << 8;
        new Image(32, 1, row).getGraphics().copyArea(0, 0, 16, 1, 5, 0, 0);
        int after = row[0] & 0xff | (row[1] & 0xff) << 8 | (row[2] & 0xff) << 16;
        check((after >> 5 & 0xffff) == before, "overlapping copy of an image");
        t = System.nanoTime();
        for (int i = 0; i < 100; i++) { LCD.setPixel(i, 100, 1); LCD.refresh(); }
        System.out.println("INFO  drawing " + (System.nanoTime() - t) / 100000 + " us");
        Button.LEDPattern(4);
        Button.LEDPattern(0);
    }
}
