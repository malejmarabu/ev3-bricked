package dev.bricked.robotics.mapping;

import dev.bricked.robotics.mapping.NavigationModel.NavEvent;

public interface NavEventListener {
	public void whenConnected();
	
	public void eventReceived(NavEvent navEvent);
}
