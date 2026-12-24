package dev.bricked.idea;

import com.intellij.ui.JBColor;
import com.intellij.util.ui.JBUI;
import com.intellij.util.ui.UIUtil;

import javax.accessibility.AccessibleContext;
import javax.accessibility.AccessibleRole;
import javax.swing.JComponent;
import java.awt.BasicStroke;
import java.awt.Color;
import java.awt.Cursor;
import java.awt.Dimension;
import java.awt.Font;
import java.awt.GradientPaint;
import java.awt.Graphics;
import java.awt.Graphics2D;
import java.awt.RenderingHints;
import java.awt.Shape;
import java.awt.event.FocusAdapter;
import java.awt.event.FocusEvent;
import java.awt.event.KeyAdapter;
import java.awt.event.KeyEvent;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.awt.geom.Path2D;
import java.awt.geom.Rectangle2D;
import java.awt.geom.RoundRectangle2D;
import java.awt.image.BufferedImage;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.function.BiConsumer;

/** The brick with its display, buttons and ports. The same drawing is in tools/vscode/media/panel.html. */
final class BrickView extends JComponent {
    // the drawing has 240 x 344 units, so a pixel of the display is one unit
    private static final int WIDTH = 240;
    private static final Color EDGE = new Color(0xA9ABA8), DARK = new Color(0x3B3F42), LIGHT = new Color(0xB4C4A8);

    private record Key(String name, String tip, boolean dark, Shape cap, Shape mark) {}

    private final Map<String, Key> keys = new LinkedHashMap<>();
    private final Map<String, String> ports = new HashMap<>();
    private final BufferedImage image = new BufferedImage(178, 128, BufferedImage.TYPE_INT_RGB);
    private final BiConsumer<String, Long> press;
    private String name = "", hover = "", down = "";
    private boolean connected, runs;
    private long since;
    private boolean display = true, buttons = true, sockets = true;

    /** press gets the name of the button and how long it was held in milliseconds */
    BrickView(BiConsumer<String, Long> press) {
        this.press = press;
        add("back", "Back (Esc)", true, new RoundRectangle2D.Double(22, 196, 50, 22, 12, 12), path(43, 202, 38, 207, 43, 212, Double.NaN, 0, 38, 207, 50, 207));
        add("up", "Up", false, vertical(200, 1), triangle(120, 206, 127, 216, 113, 216));
        add("left", "Left", false, horizontal(50, 1), triangle(61, 252, 73, 244, 73, 260));
        add("enter", "Enter", true, new RoundRectangle2D.Double(100, 232, 40, 40, 12, 12), null);
        add("right", "Right", false, horizontal(190, -1), triangle(179, 252, 167, 244, 167, 260));
        add("down", "Down", false, vertical(304, -1), triangle(120, 298, 127, 288, 113, 288));
        disconnected();
        setFocusable(true);
        final MouseAdapter mouse = new MouseAdapter() {
            @Override
            public void mouseMoved(MouseEvent e) {
                final String now = at(e);
                if (now.equals(hover)) return;
                hover = now;
                setCursor(Cursor.getPredefinedCursor(now.isEmpty() ? Cursor.DEFAULT_CURSOR : Cursor.HAND_CURSOR));
                repaint();
            }

            @Override
            public void mouseExited(MouseEvent e) {
                hover = "";
                repaint();
            }

            @Override
            public void mousePressed(MouseEvent e) {
                requestFocusInWindow();
                if (e.getButton() == MouseEvent.BUTTON1) push(at(e));
            }

            @Override
            public void mouseReleased(MouseEvent e) {
                if (e.getButton() == MouseEvent.BUTTON1) release(true);
            }
        };
        addMouseListener(mouse);
        addMouseMotionListener(mouse);
        addKeyListener(new KeyAdapter() {
            @Override
            public void keyPressed(KeyEvent e) {
                final String key = keyOf(e);
                if (key.isEmpty() || !buttons) return;
                e.consume();
                if (down.isEmpty()) push(key);
            }

            @Override
            public void keyReleased(KeyEvent e) {
                if (!keyOf(e).equals(down)) return;
                e.consume();
                release(true);
            }
        });
        addFocusListener(new FocusAdapter() {
            @Override
            public void focusGained(FocusEvent e) {
                repaint();
            }

            @Override
            public void focusLost(FocusEvent e) {
                release(false);
            }
        });
        setToolTipText("");
    }

    /** Which parts are drawn. The rest of the brick moves together. */
    void parts(boolean display, boolean buttons, boolean ports) {
        this.display = display;
        this.buttons = buttons;
        sockets = ports;
        hover = down = "";
        setVisible(display || buttons);
        revalidate();
        repaint();
    }

    // the buttons are under the display, or in its place
    private int shift() {
        return display ? 0 : -158;
    }

    /** The lower edge of the brick */
    private int bottom() {
        return buttons ? 322 + shift() : 201;
    }

    private int first() {
        return sockets ? 0 : 20;
    }

    private int height() {
        return bottom() + (sockets ? 22 : 2) - first();
    }

    void connected(String brick) {
        connected = true;
        name = brick;
        repaint();
    }

    void disconnected() {
        connected = runs = false;
        name = "";
        ports.clear();
        final Graphics2D g = image.createGraphics();
        g.setColor(LIGHT);
        g.fillRect(0, 0, 178, 128);
        g.dispose();
        repaint();
    }

    void show(byte[] picture) {
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 178; ++x) image.setRGB(x, y, (picture[23 * y + x / 8] & 0x80 >> x % 8) != 0 ? 0x1C241C : LIGHT.getRGB());
        repaint();
    }

    /** devices: port -> name of the motor or the sensor */
    void state(boolean runs, Map<String, String> devices) {
        if (this.runs == runs && ports.equals(devices)) return;
        this.runs = runs;
        ports.clear();
        ports.putAll(devices);
        repaint();
    }

    private void push(String key) {
        if (key.isEmpty()) return;
        down = key;
        since = System.nanoTime();
        repaint();
    }

    private void release(boolean send) {
        final String key = down;
        down = "";
        repaint();
        // A button that is held here is held on the brick too.
        if (send && !key.isEmpty()) press.accept(key, Math.clamp((System.nanoTime() - since) / 1_000_000, 80L, 6000L));
    }

    private static String keyOf(KeyEvent e) {
        if (e.isControlDown() || e.isAltDown() || e.isMetaDown()) return "";
        return switch (e.getKeyCode()) {
            case KeyEvent.VK_UP -> "up";
            case KeyEvent.VK_DOWN -> "down";
            case KeyEvent.VK_LEFT -> "left";
            case KeyEvent.VK_RIGHT -> "right";
            case KeyEvent.VK_ENTER -> "enter";
            case KeyEvent.VK_ESCAPE, KeyEvent.VK_BACK_SPACE -> "back";
            default -> "";
        };
    }

    // ---------------------------------------------------------------- shapes

    private void add(String name, String tip, boolean dark, Shape cap, Shape mark) {
        keys.put(name, new Key(name, tip, dark, cap, mark));
    }

    private static Shape path(double... p) {
        final Path2D out = new Path2D.Double();
        boolean start = true;
        for (int i = 0; i < p.length; i += 2) {
            if (Double.isNaN(p[i])) start = true;
            else if (start) {
                out.moveTo(p[i], p[i + 1]);
                start = false;
            } else out.lineTo(p[i], p[i + 1]);
        }
        return out;
    }

    private static Shape triangle(double... p) {
        final Path2D out = (Path2D) path(p);
        out.closePath();
        return out;
    }

    /** Up, or down with d = -1. y is the outer edge. */
    private static Shape vertical(double y, int d) {
        final Path2D p = new Path2D.Double();
        p.moveTo(96, y);
        p.lineTo(144, y);
        p.quadTo(150, y, 149, y + 6 * d);
        p.lineTo(146, y + 20 * d);
        p.quadTo(145, y + 24 * d, 141, y + 24 * d);
        p.lineTo(99, y + 24 * d);
        p.quadTo(95, y + 24 * d, 94, y + 20 * d);
        p.lineTo(91, y + 6 * d);
        p.quadTo(90, y, 96, y);
        p.closePath();
        return p;
    }

    /** Left, or right with d = -1. x is the outer edge. */
    private static Shape horizontal(double x, int d) {
        final Path2D p = new Path2D.Double();
        p.moveTo(x, 234);
        p.quadTo(x, 228, x + 6 * d, 229);
        p.lineTo(x + 38 * d, 232);
        p.quadTo(x + 42 * d, 233, x + 42 * d, 237);
        p.lineTo(x + 42 * d, 267);
        p.quadTo(x + 42 * d, 271, x + 38 * d, 272);
        p.lineTo(x + 6 * d, 275);
        p.quadTo(x, 276, x, 270);
        p.closePath();
        return p;
    }

    private Rectangle2D port(int i) {
        return new Rectangle2D.Double(27 + 50 * (i % 4), i < 4 ? 4 : bottom() - 8, 36, 26);
    }

    // ---------------------------------------------------------------- drawing

    private double scale() {
        return Math.max(0.01, Math.min(getWidth() / (double) WIDTH, getHeight() / (double) height()));
    }

    private double left() {
        return (getWidth() - WIDTH * scale()) / 2;
    }

    private double[] units(MouseEvent e) {
        return new double[] {(e.getX() - left()) / scale(), e.getY() / scale() + first()};
    }

    private String at(MouseEvent e) {
        final double[] p = units(e);
        if (buttons) for (Key k : keys.values()) if (k.cap.contains(p[0], p[1] - shift())) return k.name;
        return "";
    }

    @Override
    public String getToolTipText(MouseEvent e) {
        final String key = at(e);
        if (!key.isEmpty()) return keys.get(key).tip;
        final double[] p = units(e);
        for (int i = 0; sockets && i < 8; ++i) {
            final String port = "ABCD1234".substring(i, i + 1);
            if (port(i).contains(p[0], p[1])) return port + ": " + ports.getOrDefault(port, "nothing");
        }
        return null;
    }

    @Override
    protected void paintComponent(Graphics graphics) {
        final Graphics2D g = (Graphics2D) graphics.create();
        g.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);
        g.setRenderingHint(RenderingHints.KEY_TEXT_ANTIALIASING, RenderingHints.VALUE_TEXT_ANTIALIAS_ON);
        g.setRenderingHint(RenderingHints.KEY_STROKE_CONTROL, RenderingHints.VALUE_STROKE_PURE);
        g.translate(left(), 0);
        g.scale(scale(), scale());
        g.translate(0, -first());

        g.setFont(UIUtil.getLabelFont().deriveFont(Font.BOLD, 9f));
        for (int i = 0; sockets && i < 8; ++i) {
            final Rectangle2D r = port(i);
            final String port = "ABCD1234".substring(i, i + 1);
            final boolean used = ports.containsKey(port);
            g.setColor(used ? new Color(0x2F7D3B) : new Color(0x35383A));
            g.fill(new RoundRectangle2D.Double(r.getX(), r.getY(), r.getWidth(), r.getHeight(), 8, 8));
            g.setColor(used ? Color.WHITE : new Color(0x9DA09F));
            g.drawString(port, (float) (r.getCenterX() - g.getFontMetrics().stringWidth(port) / 2.0), i < 4 ? 16 : bottom() + 13);
        }

        final Shape body = new RoundRectangle2D.Double(4, 22, 232, bottom() - 22, 28, 28);
        g.setPaint(new GradientPaint(0, 22, new Color(0xE9E9E6), 0, bottom(), new Color(0xD2D3D0)));
        g.fill(body);
        g.setColor(EDGE);
        g.setStroke(new BasicStroke(1));
        g.draw(body);
        if (isFocusOwner()) {
            g.setColor(JBColor.namedColor("Component.focusColor", new JBColor(0x3574F0, 0x3574F0)));
            g.setStroke(new BasicStroke(2));
            g.draw(body);
        }
        if (display) {
            g.setColor(DARK);
            g.fill(new RoundRectangle2D.Double(21, 39, 198, 148, 16, 16));
            g.setRenderingHint(RenderingHints.KEY_INTERPOLATION, RenderingHints.VALUE_INTERPOLATION_NEAREST_NEIGHBOR);
            g.drawImage(image, 31, 49, 178, 128, null);
        }
        if (buttons) {
            g.translate(0, shift());
            paintButtons(g);
        }
        g.dispose();
    }

    private void paintButtons(Graphics2D g) {
        g.setColor(!connected ? EDGE : runs ? new Color(0xF0A020) : new Color(0x55C23A));
        g.setStroke(new BasicStroke(3));
        g.draw(new RoundRectangle2D.Double(95.5, 227.5, 49, 49, 20, 20));

        for (Key k : keys.values()) {
            final boolean pressed = k.name.equals(down), over = k.name.equals(hover);
            g.setColor(new Color(k.dark ? pressed ? 0x3C3F41 : over ? 0x6A6F72 : 0x55595C : pressed ? 0xC9CBC8 : over ? 0xFFFFFF : 0xF1F1EE));
            g.fill(k.cap);
            g.setColor(k.dark ? new Color(0x3C3F41) : EDGE);
            g.setStroke(new BasicStroke(1));
            g.draw(k.cap);
            if (k.mark == null) continue;
            if (k.dark) {
                g.setColor(new Color(0xE8E8E6));
                g.setStroke(new BasicStroke(2, BasicStroke.CAP_ROUND, BasicStroke.JOIN_ROUND));
                g.draw(k.mark);
            } else {
                g.setColor(new Color(0x6D7072));
                g.fill(k.mark);
            }
        }

        final String text = name.length() > 9 ? name.substring(0, 8) + "…" : name;
        g.setFont(UIUtil.getLabelFont().deriveFont(Font.BOLD, 10f));
        g.setColor(new Color(0x6D7072));
        g.drawString(text, (float) (205 - g.getFontMetrics().stringWidth(text) / 2.0), 211);
    }

    @Override
    public AccessibleContext getAccessibleContext() {
        if (accessibleContext == null) {
            accessibleContext = new AccessibleJComponent() {
                @Override
                public AccessibleRole getAccessibleRole() {
                    return AccessibleRole.CANVAS;
                }
            };
            accessibleContext.setAccessibleName("Brick: arrows, Enter and Esc press its buttons");
        }
        return accessibleContext;
    }

    @Override
    public Dimension getPreferredSize() {
        return JBUI.size(WIDTH, height());
    }

    @Override
    public Dimension getMinimumSize() {
        return JBUI.size(WIDTH / 2, height() / 2);
    }

    @Override
    public Dimension getMaximumSize() {
        return JBUI.size(WIDTH * 3 / 2, height() * 3 / 2);
    }
}
