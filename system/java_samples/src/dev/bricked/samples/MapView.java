package dev.bricked.samples;

import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.robotics.geometry.Line;
import dev.bricked.robotics.geometry.Rectangle;
import dev.bricked.robotics.mapping.LineMap;
import dev.bricked.robotics.navigation.Pose;

/** Draws a map and things in it on the display, with the y axis pointing up. */
final class MapView {
    private static final int TOP = 12;

    private final GraphicsLCD lcd;
    private final LineMap map;
    private final float scale;

    MapView(GraphicsLCD lcd, LineMap map) {
        this.lcd = lcd;
        this.map = map;
        Rectangle area = map.getBoundingRect();
        scale = Math.min((lcd.getWidth() - 1) / (float) area.getWidth(),
                (lcd.getHeight() - TOP - 1) / (float) area.getHeight());
    }

    private int x(double x) { return (int) Math.round(x * scale); }
    private int y(double y) { return lcd.getHeight() - 1 - (int) Math.round(y * scale); }

    /** Starts a new picture with a line of text above the map. */
    void begin(String text) {
        lcd.clear();
        lcd.drawString(text, 0, 1, 0);
        for (Line l : map.getLines())
            line(l.x1, l.y1, l.x2, l.y2);
    }

    void line(double x1, double y1, double x2, double y2) {
        lcd.drawLine(x(x1), y(y1), x(x2), y(y2));
    }

    void dot(double x, double y) {
        lcd.setPixel(x(x), y(y), 1); // 1 = black
    }

    /** A circle with a line in the direction of the robot. */
    void robot(Pose pose) {
        double heading = Math.toRadians(pose.getHeading());
        int x = x(pose.getX()), y = y(pose.getY());
        lcd.drawArc(x - 4, y - 4, 8, 8, 0, 360);
        lcd.drawLine(x, y, x + (int) Math.round(8 * Math.cos(heading)), y - (int) Math.round(8 * Math.sin(heading)));
    }

    void show() {
        lcd.refresh();
    }
}
