package dev.bricked.samples;

import java.util.Random;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.robotics.RangeReadings;
import dev.bricked.robotics.geometry.Line;
import dev.bricked.robotics.geometry.Rectangle;
import dev.bricked.robotics.localization.MCLParticleSet;
import dev.bricked.robotics.localization.MCLPoseProvider;
import dev.bricked.robotics.mapping.LineMap;
import dev.bricked.robotics.navigation.Move;
import dev.bricked.robotics.navigation.Pose;

/**
 * Monte Carlo localization: a robot finds out where it is in a known room only from
 * distances to the walls. It starts with many random guesses (dots); after every move
 * the guesses that do not fit the measured distances disappear.
 *
 * The robot (a circle) is simulated, so no motors or sensors are needed. Distances
 * are in centimetres, the filter is tuned for them.
 */
public class MCLTest {
    private static final LineMap ROOM = new LineMap(new Line[] {
        new Line(0, 0, 250, 0), new Line(250, 0, 250, 100), new Line(250, 100, 180, 100), new Line(180, 100, 180, 160),
        new Line(180, 160, 0, 160), new Line(0, 160, 0, 60), new Line(0, 60, 30, 60), new Line(30, 60, 30, 0)
    }, new Rectangle(0, 0, 250, 160));
    private static final float[] ANGLES = {-90, -45, 0, 45, 90};
    private static final int GUESSES = 800;

    private final Random random = new Random();
    private final MCLPoseProvider locator = new MCLPoseProvider(ROOM, GUESSES, 5);
    private final Pose robot = new Pose(60, 40, 30);

    public static void main(String[] args) {
        GraphicsLCD lcd = Intro.show("Where am I?",
                "A simulated robot finds its", "place in a room. Dots are", "guesses, the circle is the", "robot.", "", "ENTER moves it,", "ESC is the end.");
        new MCLTest().run(new MapView(lcd, ROOM));
    }

    private void run(MapView view) {
        locator.generateParticles();
        String text = "No idea yet";
        do {
            draw(view, text);
            if (Button.waitForAnyPress(1500) == Button.ID_ESCAPE)
                return;
            move();
            if (!locator.update(measure()))
                locator.generateParticles(); // no guess fits, so start again
            locator.estimatePose();
            text = "Error " + Math.round(robot.distanceTo(locator.getEstimatedPose().getLocation())) + " cm, spread "
                    + Math.round(Math.max(locator.getXRange(), locator.getYRange())) + " cm";
        } while (true);
    }

    /** Turns to a free direction and goes a bit; the guesses move the same way. */
    private void move() {
        float turn;
        do {
            turn = random.nextInt(240) - 120;
        } while (distance(turn) < 40);
        robot.rotateUpdate(turn);
        locator.moveStopped(new Move(0, turn, false), null);
        robot.moveUpdate(20);
        locator.moveStopped(new Move(20, 0, false), null);
    }

    private RangeReadings measure() {
        RangeReadings readings = new RangeReadings(ANGLES.length);
        for (int i = 0; i < ANGLES.length; i++)
            readings.setRange(i, ANGLES[i], distance(ANGLES[i]) + (float) random.nextGaussian());
        return readings;
    }

    private float distance(float angle) {
        return ROOM.range(new Pose(robot.getX(), robot.getY(), robot.getHeading() + angle));
    }

    private void draw(MapView view, String text) {
        view.begin(text);
        MCLParticleSet guesses = locator.getParticles();
        for (int i = 0; i < guesses.numParticles(); i++) {
            Pose guess = guesses.getParticle(i).getPose();
            view.dot(guess.getX(), guess.getY());
        }
        view.robot(robot);
        view.show();
    }
}
