package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3ColorSensor;
import dev.bricked.robotics.SampleProvider;
import dev.bricked.robotics.filter.AbstractFilter;
import dev.bricked.robotics.filter.MedianFilter;

/**
 * Filters change samples of a sensor before the program gets them. They can be put
 * one after another and it is easy to write your own.
 */
public class SensorFilter {
    public static void main(String[] args) {
        GraphicsLCD lcd = Intro.show("Sensor filter",
                "Color sensor in 3.", "", "Move it over a light and a", "dark place. The filter", "learns both and gives 0 to", "100 % between them.");
        EV3ColorSensor sensor = new EV3ColorSensor(SensorPort.S3);
        SampleProvider light = sensor.getRedMode();
        // the median of 5 samples removes random errors
        SampleProvider filtered = new Calibration(new MedianFilter(light, 5));
        float[] before = new float[light.sampleSize()], after = new float[filtered.sampleSize()];

        do {
            light.fetchSample(before, 0);
            filtered.fetchSample(after, 0);
            lcd.clear();
            bar(lcd, "Sensor", before[0], 20);
            bar(lcd, "Filter", after[0], 70);
            lcd.refresh();
        } while (Button.waitForAnyPress(50) != Button.ID_ESCAPE);
        sensor.close();
    }

    private static void bar(GraphicsLCD lcd, String name, float value, int y) {
        int percent = Math.round(value * 100);
        lcd.drawString(name + " " + percent + " %", 8, y, 0);
        lcd.drawProgressBar(8, y + 12, 160, 14, percent);
    }

    /** Stretches samples to 0..1 between the smallest and the largest one so far. */
    private static class Calibration extends AbstractFilter {
        private final float[] low, high;

        Calibration(SampleProvider source) {
            super(source);
            low = new float[sampleSize];
            high = new float[sampleSize];
            java.util.Arrays.fill(low, Float.POSITIVE_INFINITY);
            java.util.Arrays.fill(high, Float.NEGATIVE_INFINITY);
        }

        @Override
        public void fetchSample(float[] sample, int offset) {
            super.fetchSample(sample, offset);
            for (int i = 0; i < sampleSize; i++) {
                float value = sample[offset + i];
                low[i] = Math.min(low[i], value);
                high[i] = Math.max(high[i], value);
                sample[offset + i] = high[i] > low[i] ? (value - low[i]) / (high[i] - low[i]) : 0;
            }
        }
    }
}
