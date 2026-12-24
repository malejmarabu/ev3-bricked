package dev.bricked.samples.original;

import java.io.IOException;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.robotics.RangeFinderAdapter;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.robotics.mapping.EV3NavigationModel;
import dev.bricked.robotics.mapping.NavEventListener;
import dev.bricked.robotics.mapping.NavigationModel.NavEvent;
import dev.bricked.robotics.navigation.DifferentialPilot;
import dev.bricked.robotics.navigation.Move.MoveType;
import dev.bricked.robotics.navigation.Navigator;
import dev.bricked.robotics.objectdetection.Feature;
import dev.bricked.robotics.objectdetection.FeatureDetector;
import dev.bricked.robotics.objectdetection.FeatureListener;
import dev.bricked.robotics.objectdetection.RangeFeatureDetector;
import dev.bricked.utility.PilotProps;

/**
 * Used with the MapTest or PathTest PC samples, or other PC mapping applications.
 * 
 * Sends moves, updated poses, features detected, waypoints reached and other navigation events
 * to the PC.
 * 
 * Receives instructions as events from the PC.
 * 
 * @author Lawrie Griffiths
 */
public class MapTest implements NavEventListener {
	public static final float MAX_DISTANCE = 50f;
	public static final int DETECTOR_DELAY = 1000;
	
	private EV3NavigationModel model;
	
	public static void main(String[] args) throws Exception {
		(new MapTest()).run();
	}
	
	public void run() throws Exception {
    	model = new EV3NavigationModel();
    	model.addListener(this);
    	model.setDebug(true);
    	model.setSendMoveStart(true);

    	Button.waitForAnyPress();
    	model.shutDown();
	}

	public void whenConnected() {
    	PilotProps pp = new PilotProps();
    	try {
    		pp.loadPersistentValues();
    	} catch (IOException ioe) {
    		System.exit(1);
    	}
    	float wheelDiameter = Float.parseFloat(pp.getProperty(PilotProps.KEY_WHEELDIAMETER, "4.96"));
    	float trackWidth = Float.parseFloat(pp.getProperty(PilotProps.KEY_TRACKWIDTH, "13.0"));
    	RegulatedMotor leftMotor = PilotProps.getMotor(pp.getProperty(PilotProps.KEY_LEFTMOTOR, "B"));
    	RegulatedMotor rightMotor = PilotProps.getMotor(pp.getProperty(PilotProps.KEY_RIGHTMOTOR, "C"));
    	boolean reverse = Boolean.parseBoolean(pp.getProperty(PilotProps.KEY_REVERSE,"false"));
    	
    	final DifferentialPilot robot = new DifferentialPilot(wheelDiameter,trackWidth,leftMotor,rightMotor,reverse);
    	final Navigator navigator = new Navigator(robot);
    	EV3IRSensor ir = new EV3IRSensor(SensorPort.S1);
    	RangeFeatureDetector detector = new RangeFeatureDetector(new RangeFinderAdapter(ir.getDistanceMode()), MAX_DISTANCE, DETECTOR_DELAY);
		
    	// Adding the navigator, adds the pilot and pose provider as well
    	model.addNavigator(navigator);
    	
    	// Add the feature detector and start it. 
    	// Give it a pose provider, so that it records the pose when a feature was detected
    	model.addFeatureDetector(detector);
    	detector.enableDetection(true);
    	detector.setPoseProvider(navigator.getPoseProvider());
    	
    	// Stop if an obstacle is detected, unless doing a rotate
    	detector.addListener(new FeatureListener() {
			public void featureDetected(Feature feature, FeatureDetector detector) {
				if (robot.isMoving() && robot.getMovement().getMoveType() != MoveType.ROTATE) {
					robot.stop();
					if (navigator.isMoving()) navigator.stop();
				}					
			}		
    	});
	}

	public void eventReceived(NavEvent navEvent) {
		// Nothing
	}
}
