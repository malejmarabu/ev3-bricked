package dev.bricked.samples;

import java.io.IOException;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.robotics.geometry.Line;
import dev.bricked.robotics.geometry.Rectangle;
import dev.bricked.robotics.mapping.LineMap;
import dev.bricked.robotics.navigation.DestinationUnreachableException;
import dev.bricked.robotics.navigation.Navigator;
import dev.bricked.robotics.navigation.Pose;
import dev.bricked.robotics.navigation.Waypoint;
import dev.bricked.robotics.pathfinding.Path;
import dev.bricked.robotics.pathfinding.ShortestPathFinder;

/** Finds the shortest way around an obstacle in a map and drives it. */
public class MapTest {
    /** A room of 1200 x 800 mm with a wall that reaches from the bottom to the middle. */
    private static final LineMap ROOM = new LineMap(new Line[] {
        new Line(0, 0, 1200, 0), new Line(1200, 0, 1200, 800), new Line(1200, 800, 0, 800), new Line(0, 800, 0, 0),
        new Line(550, 0, 550, 450), new Line(550, 450, 650, 450), new Line(650, 450, 650, 0)
    }, new Rectangle(0, 0, 1200, 800));
    private static final Pose START = new Pose(200, 200, 0);
    private static final Waypoint FINISH = new Waypoint(1000, 200);
    private static final int CLEARANCE = 150; // half of the robot and a bit more

    public static void main(String[] args) throws IOException, DestinationUnreachableException {
        GraphicsLCD lcd = Intro.show("Way in a map",
                "Drives around a wall in a", "room of 120 x 80 cm.", "", "Put the robot 20 cm from", "the left bottom corner,", "looking to the right.", "Wheels: see PilotParams");
        ShortestPathFinder finder = new ShortestPathFinder(ROOM);
        finder.lengthenLines(CLEARANCE);
        Path path = finder.findRoute(START, FINISH);

        Robot robot = new Robot();
        Navigator navigator = new Navigator(robot.pilot);
        navigator.getPoseProvider().setPose(START);
        navigator.followPath(copy(path));

        MapView view = new MapView(lcd, ROOM);
        while (!navigator.pathCompleted()) {
            draw(view, path, navigator.getPoseProvider().getPose(), "Driving, ESC stops");
            if (Button.waitForAnyPress(200) == Button.ID_ESCAPE) {
                navigator.stop();
                break;
            }
        }
        draw(view, path, navigator.getPoseProvider().getPose(), "Finished, press a button");
        Button.waitForAnyPress();
        robot.close();
        System.exit(0); // the navigator has its own thread
    }

    /** The navigator removes points that it has reached. */
    private static Path copy(Path path) {
        Path copy = new Path();
        copy.addAll(path);
        return copy;
    }

    private static void draw(MapView view, Path path, Pose robot, String text) {
        view.begin(text);
        double x = START.getX(), y = START.getY();
        for (Waypoint point : path) {
            view.line(x, y, point.getX(), point.getY());
            x = point.getX();
            y = point.getY();
        }
        view.robot(robot);
        view.show();
    }
}
