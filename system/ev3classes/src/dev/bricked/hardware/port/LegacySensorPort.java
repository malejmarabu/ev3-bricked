package dev.bricked.hardware.port;

import dev.bricked.hardware.port.AnalogPort;

/**
 * Abstraction for a port that supports legacy RCX sensors.
 * 
 * @author Lawrie Griffiths.
 *
 */
public interface LegacySensorPort extends AnalogPort {
	public void activate();	
	public void passivate();
}
