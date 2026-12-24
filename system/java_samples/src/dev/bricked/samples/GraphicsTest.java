package dev.bricked.samples;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.Font;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.lcd.Image;

/** What the display can draw. The pages change by themselves, ENTER skips one. */
public class GraphicsTest {
    private static final int PAGES = 6;

    private final GraphicsLCD lcd;
    private final int width, height;

    private GraphicsTest(GraphicsLCD lcd) {
        this.lcd = lcd;
        width = lcd.getWidth();
        height = lcd.getHeight();
    }

    public static void main(String[] args) {
        new GraphicsTest(Intro.show("Graphics", "Fonts, lines, images and", "animation.", "", "ENTER shows the next page."))
                .run();
    }

    private void run() {
        for (int page = 0; ; page = (page + 1) % PAGES) {
            lcd.clear();
            int button = page == PAGES - 1 ? animation() : show(page);
            if (button == Button.ID_ESCAPE)
                return;
        }
    }

    private int show(int page) {
        switch (page) {
            case 0: fonts(); break;
            case 1: lines(); break;
            case 2: shapes(); break;
            case 3: images(); break;
            default: inversion(); break;
        }
        lcd.refresh();
        return Button.waitForAnyPress(4000);
    }

    private void fonts() {
        Font[] fonts = {Font.getSmallFont(), Font.getDefaultFont(), Font.getLargeFont()};
        String[] names = {"Small font", "Default font", "Large"};
        int y = 4;
        for (int i = 0; i < fonts.length; i++) {
            lcd.setFont(fonts[i]);
            lcd.drawString(names[i], 4, y, 0);
            y += fonts[i].getHeight() + 8;
        }
        lcd.setFont(Font.getSmallFont());
        lcd.drawString("to the right", width - 4, height - 12, GraphicsLCD.RIGHT);
    }

    private void lines() {
        for (int x = 0; x < width; x += 8) {
            lcd.drawLine(0, height - 1, x, 0);
            lcd.drawLine(width - 1, 0, x, height - 1);
        }
    }

    private void shapes() {
        lcd.drawRect(6, 8, 46, 34);
        lcd.fillRect(66, 8, 46, 34);
        lcd.drawRoundRect(126, 8, 46, 34, 14, 14);
        lcd.drawArc(8, 54, 42, 42, 0, 360);
        lcd.fillArc(68, 54, 42, 42, 45, 270);
        lcd.setStrokeStyle(GraphicsLCD.DOTTED);
        lcd.drawRect(126, 58, 46, 34);
        lcd.setStrokeStyle(GraphicsLCD.SOLID);
        lcd.drawProgressBar(6, 108, 166, 12, 65);
    }

    private void images() {
        Image arrow = arrow();
        int[] turns = {GraphicsLCD.TRANS_NONE, GraphicsLCD.TRANS_ROT90, GraphicsLCD.TRANS_ROT180, GraphicsLCD.TRANS_ROT270};
        for (int i = 0; i < turns.length; i++)
            lcd.drawRegion(arrow, 0, 0, arrow.getWidth(), arrow.getHeight(), turns[i], 8 + i * 42, 40, 0);
        lcd.drawCenteredString("One image, four directions", 14);
    }

    /** An image can be drawn like the display. */
    private static Image arrow() {
        Image image = Image.createImage(32, 32);
        GraphicsLCD g = image.getGraphics();
        for (int i = 0; i < 14; i++)
            g.drawLine(16 - i, 2 + i, 16 + i, 2 + i);
        g.fillRect(11, 16, 11, 14);
        return image;
    }

    private void inversion() {
        lcd.fillRect(0, 0, width / 2, height);
        lcd.drawString("White on black", 2, 60, 0, true);
        lcd.drawString("and back", width / 2 + 8, 60, 0);
    }

    /** A ball that moves as fast as the display can draw. */
    private int animation() {
        int x = 20, y = 30, dx = 3, dy = 2, frames = 0;
        long start = System.currentTimeMillis();
        while (true) {
            int button = Button.readButtons();
            long time = System.currentTimeMillis() - start;
            if (button != 0 || time > 6000) {
                Button.discardEvents();
                return button;
            }
            x += dx;
            y += dy;
            if (x < 1 || x > width - 22) dx = -dx;
            if (y < 14 || y > height - 22) dy = -dy;
            lcd.clear();
            lcd.drawRect(0, 12, width - 1, height - 13);
            lcd.fillArc(x, y, 20, 20, 0, 360);
            lcd.drawString(++frames * 1000L / Math.max(1, time) + " pictures per second", 0, 1, 0);
            lcd.refresh();
        }
    }
}
