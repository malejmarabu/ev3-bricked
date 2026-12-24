package dev.bricked.remote.nxt;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Collection;

import dev.bricked.hardware.Bluetooth;
import dev.bricked.hardware.BluetoothException;
import dev.bricked.hardware.DeviceException;
import dev.bricked.hardware.LocalBTDevice;
import dev.bricked.Network;
import dev.bricked.hardware.RemoteBTDevice;
import dev.bricked.utility.Delay;

/**
 * Connects the brick with another brick, a computer or a phone over Bluetooth.
 */
public class BTConnector extends NXTCommConnector {
    private volatile boolean cancelled;

    /**
     * @param target address, name, or "*" for the first device found. The device
     *               should be paired, otherwise pairing starts.
     * @return the connection, or null when it failed; the reason is printed
     */
    @Override
    public BTConnection connect(String target, int mode) {
        try {
            String address = find(target);
            if (address == null) {
                System.err.println("No Bluetooth device " + target + " was found");
                return null;
            }
            Network.call("bt", "connect", address, "serial");
            return waitForLine(5000) ? new BTConnection(address, mode) : null;
        } catch (DeviceException | BluetoothException | IOException e) {
            System.err.println("Cannot connect to " + target + ": " + e.getMessage());
            return null;
        }
    }

    private static String find(String target) {
        if (target != null && target.matches("(\\p{XDigit}{2}:){5}\\p{XDigit}{2}"))
            return target.toUpperCase();
        boolean any = target == null || target.isEmpty() || target.equals("*");
        LocalBTDevice local = Bluetooth.getLocalDevice();
        Collection<RemoteBTDevice> devices = new ArrayList<RemoteBTDevice>();
        if (!any)
            devices.addAll(local.getPairedDevices());
        String address = pick(devices, target, any);
        return address != null ? address : pick(local.search(), target, any);
    }

    private static String pick(Collection<RemoteBTDevice> devices, String name, boolean any) {
        for (RemoteBTDevice device : devices)
            if (any || name.equals(device.getName()))
                return device.getAddress();
        return null;
    }

    /**
     * Waits until another device opens the serial port of the brick.
     *
     * @param timeout in ms, 0 = no limit
     * @return the connection, or null after the timeout
     */
    @Override
    public BTConnection waitForConnection(int timeout, int mode) {
        try {
            Bluetooth.getLocalDevice().setPower(true);
            return waitForLine(timeout) ? new BTConnection(null, mode) : null;
        } catch (BluetoothException | IOException e) {
            System.err.println("Cannot wait for a connection: " + e.getMessage());
            return null;
        }
    }

    private boolean waitForLine(int timeout) {
        long end = System.nanoTime() + timeout * 1000000L;
        cancelled = false;
        while (!BTConnection.LINE.exists()) {
            if (cancelled || (timeout > 0 && System.nanoTime() >= end))
                return false;
            Delay.msDelay(100);
        }
        return true;
    }

    /** Ends waitForConnection() of another thread. */
    @Override
    public boolean cancel() {
        cancelled = true;
        return true;
    }
}
