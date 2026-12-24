package dev.bricked.utility;

import dev.bricked.hardware.device.IRLink;
import dev.bricked.hardware.device.IRTransmitter;
import dev.bricked.hardware.port.I2CPort;
import dev.bricked.hardware.sensor.HiTechnicAccelerometer;
import dev.bricked.hardware.sensor.I2CSensor;
import dev.bricked.hardware.sensor.MindsensorsAccelerometer;
import dev.bricked.hardware.sensor.SensorMode;

/**
 * Factory for I2C sensor implementations.
 * Tests what make of sensor is connected to a port and creates 
 * an instance of the appropriate class for a given sensor interface.
 * 
 * @author Lawrie Griffiths
 *
 */
public class SensorSelector {
	
	private static final String MINDSENSORS_ID = "mndsnsrs";
	private static final String HITECHNIC_ID = "hitechnc";
		
	public static SensorMode createAccelerometer(I2CPort port) throws SensorSelectorException {
		I2CSensor tester = new I2CSensor(port);
		String type = tester.getVendorID().toLowerCase();
		
		if (type.equals(MINDSENSORS_ID))
			return new MindsensorsAccelerometer(port).getAccelerationMode();
		if (type.equals(HITECHNIC_ID))
			return new HiTechnicAccelerometer(port).getAccelerationMode();
		
		throw new SensorSelectorException("No Such Sensor");	
	}
	
	public static IRTransmitter createIRTransmitter(I2CPort port) throws SensorSelectorException {
		I2CSensor tester = new I2CSensor(port);
		String type = tester.getVendorID().toLowerCase();
		
		if (type.equals(HITECHNIC_ID))
			return new IRLink(port);
		
		throw new SensorSelectorException("No Such Sensor");	
	}		
}
