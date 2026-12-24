package dev.bricked.samples.original;

import dev.bricked.hardware.motor.Motor;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.hardware.sensor.EV3UltrasonicSensor;
import dev.bricked.robotics.FixedRangeScanner;
import dev.bricked.robotics.RangeFinder;
import dev.bricked.robotics.RangeFinderAdapter;
import dev.bricked.robotics.RangeScanner;
import dev.bricked.robotics.RegulatedMotor;
import dev.bricked.robotics.RotatingRangeScanner;
import dev.bricked.robotics.localization.MCLPoseProvider;
import dev.bricked.robotics.mapping.EV3NavigationModel;
import dev.bricked.robotics.navigation.DifferentialPilot;
import dev.bricked.robotics.navigation.Navigator;
import dev.bricked.robotics.objectdetection.RangeFeatureDetector;
import dev.bricked.utility.PilotProps;

/**
 * Used with MCLTest PC sample.
 * Change the parameters to suit your robot.
 * You can run the PilotParams sample to set up the parameters for DifferentialPilot.
 * 
 * Run this sample on the NXT, then run MCLTest on the PC and connect to the NXT.
 * 
 * This sample tests global localization. You can then put your robot down anywhere in a mapped room,
 * and watch the Monte Carlo Localization algorithm in action as it determines the location of the robot.
 * 
 * The robot must use differential steering (unless you change the pilot used) and have an ultrasonic sensor
 * for taking range readings to walls and other features. a fixed or rotating range scanner can be used. In the fixed case,
 * the pilot rotates the robot to take range readings at different angles. In the rotating case, the ultrasonic
 * sensor must be mounted on a rotating platform.
 * 
 * @author Lawrie Griffiths
 *
 */
public class MCLTest {
	private static final int GEAR_RATIO = -12;
	private static final boolean ROTATING_RANGE_SCANNER = false;
	private static final RegulatedMotor HEAD_MOTOR = Motor.A;
	private static final float[] ANGLES = {-45f,0f,45f};
	private static final int BORDER = 0;
	private static final double ROTATE_SPEED = 100f;
	private static final double TRAVEL_SPEED = 100f;
	private static final float MAX_DISTANCE = 40f;
	private static final float CLEARANCE = 20f;
	public static final int DETECTOR_DELAY = 1000;
	
	public static void main(String[] args) throws Exception {
    	PilotProps pp = new PilotProps();
    	pp.loadPersistentValues();
    	float wheelDiameter = Float.parseFloat(pp.getProperty(PilotProps.KEY_WHEELDIAMETER, "5.6"));
    	float trackWidth = Float.parseFloat(pp.getProperty(PilotProps.KEY_TRACKWIDTH, "16.0"));
    	RegulatedMotor leftMotor = PilotProps.getMotor(pp.getProperty(PilotProps.KEY_LEFTMOTOR, "B"));
    	RegulatedMotor rightMotor = PilotProps.getMotor(pp.getProperty(PilotProps.KEY_RIGHTMOTOR, "C"));
    	boolean reverse = Boolean.parseBoolean(pp.getProperty(PilotProps.KEY_REVERSE,"true"));
    	
    	DifferentialPilot robot = new DifferentialPilot(wheelDiameter,trackWidth,leftMotor,rightMotor,reverse);
    	robot.setAngularSpeed(ROTATE_SPEED);
    	robot.setLinearSpeed(TRAVEL_SPEED);
    	EV3UltrasonicSensor sonic = new EV3UltrasonicSensor(SensorPort.S1);
    	RangeFinder rf = new RangeFinderAdapter(sonic.getDistanceMode());
    	RangeFeatureDetector detector = new RangeFeatureDetector(rf, MAX_DISTANCE, DETECTOR_DELAY);
    	RangeScanner scanner;
    	if (ROTATING_RANGE_SCANNER)scanner = new RotatingRangeScanner(HEAD_MOTOR, rf, GEAR_RATIO);
    	else scanner = new FixedRangeScanner(robot, rf);
    	scanner.setAngles(ANGLES);
    	// Map and particles will be sent from the PC
    	MCLPoseProvider mcl = new MCLPoseProvider(robot, scanner, null, 0, BORDER);
    	Navigator navigator = new Navigator(robot, mcl); 	
    	EV3NavigationModel model = new EV3NavigationModel();
    	model.setDebug(true);
    	model.setRandomMoveParameters(MAX_DISTANCE, CLEARANCE);
    	// Adding the Navigator also adds the pilot, pose provider and scanner
    	model.addNavigator(navigator);
    	// Don't send the pose automatically - PC requests it when required
    	model.setAutoSendPose(false);
    	// Move started and stopped events not needed
    	model.setSendMoveStop(false);
    	model.setSendMoveStart(false);
	}
}
