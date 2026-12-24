package dev.bricked.hardware.motor;

import dev.bricked.hardware.motor.BasicMotor;
import dev.bricked.hardware.port.BasicMotorPort;
import dev.bricked.hardware.port.Port;

/**
 * Abstraction for an RCX motor.
 * 
 */
public class RCXMotor extends BasicMotor {
    
	public RCXMotor(BasicMotorPort port)
	{
		this.port = port;
	}
	
	public RCXMotor(Port port)
	{
	    this(port.open(BasicMotorPort.class));
	    releaseOnClose(this.port);
	}

}
