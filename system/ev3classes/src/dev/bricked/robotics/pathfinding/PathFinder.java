package dev.bricked.robotics.pathfinding;

import dev.bricked.robotics.navigation.DestinationUnreachableException;
import dev.bricked.robotics.navigation.Pose;
import dev.bricked.robotics.navigation.Waypoint;
import dev.bricked.robotics.navigation.WaypointListener;

/**
 * 
 * This class creates a set of waypoints connected by straight lines that lead from one location to another without
 * colliding with mapped geometry. 
 *
 */
public interface PathFinder {
	Path findRoute(Pose start, Waypoint destination) throws DestinationUnreachableException;
	
	public void addListener(WaypointListener wpl);
	
	public void startPathFinding(Pose start, Waypoint end);
}
