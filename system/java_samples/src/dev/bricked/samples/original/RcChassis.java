package dev.bricked.samples.original;

import dev.bricked.hardware.Button;
import dev.bricked.hardware.lcd.LCD;
import dev.bricked.hardware.motor.Motor;
import dev.bricked.hardware.port.SensorPort;
import dev.bricked.hardware.sensor.EV3IRSensor;
import dev.bricked.robotics.chassis.Chassis;
import dev.bricked.robotics.chassis.Wheel;
import dev.bricked.robotics.chassis.WheeledChassis;
import dev.bricked.robotics.localization.PoseProvider;
import dev.bricked.robotics.navigation.Pose;
import dev.bricked.utility.Delay;

/**
 * 
 * Test of the Chassis classes
 * 
 * Requires a wheeled vehicle with differential steering with motors connected to ports A and D.
 * 
 * An IR sensor on port 1 is used to control the vehicle.
 * 
 * @author Aswin
 *
 */
public class RcChassis {
  public static void main(String[] args) {
  
  EV3IRSensor ir = new EV3IRSensor(SensorPort.S1);
    
    
  Wheel wheel1 = WheeledChassis.modelWheel(Motor.A,43.2).offset(-72);
  Wheel wheel2 = WheeledChassis.modelWheel(Motor.D,43.2).offset(72);
  Chassis chassis = new WheeledChassis(new Wheel[]{wheel1, wheel2}, WheeledChassis.TYPE_DIFFERENTIAL); 
  PoseProvider odometer = chassis.getPoseProvider();
  double maxLinear = chassis.getMaxLinearSpeed();
  double maxAngular = chassis.getMaxAngularSpeed();
  double linear = 0;
  double angular = 0;
  double step =2;
  
  
  while (!Button.ESCAPE.isDown()) {
    int control = ir.getRemoteCommand(0);
    boolean changed = true;
    switch (control) {
    case 1:
      if (linear<100 -step ) linear += step ;
      if (linear + angular > 100) angular = 100 -linear;
      break;
    case 2:
      if (linear>-100 + step ) linear --;
      if (linear + angular < - 100) angular = -100 -linear;
      break;
    case 3:
      if (angular<100 - step) angular ++;
      if (linear + angular > 100) linear = 100 -angular;
      break;
    case 4:
      if (angular>-100 + step) angular --;
      if (linear + angular < - 100) linear = -100 -angular;
      break;
    case 9:
      linear =0;
      angular =0;
      break;
    case 10 : 
      linear =0;
      break;
    case 11 : 
      angular =0;
      break;
    default:
      changed=false;
        break;
    }
    if (changed) {
    chassis.setVelocity(maxLinear * linear/ 100, maxAngular * angular / 100); 
    }
    Pose pose = odometer.getPose();
    LCD.clear();
    LCD.drawString("xPose: " + pose.getX(), 0, 0);
    LCD.drawString("yPose: " + pose.getY(), 0, 1);
    LCD.drawString("aPose: " + pose.getHeading(), 0, 2);
    LCD.refresh();
    Delay.msDelay(50);
    }
  
  ir.close();
  
  

  }
}
