package dev.bricked.hardware;

import java.util.ArrayList;
import java.util.Collection;
import java.util.List;

import dev.bricked.Network;

/**
 * Bluetooth of the brick. All methods throw BluetoothException with the reason
 * when something fails.
 */
public class LocalBTDevice {

    private static List<String[]> call(String... command) {
        try {
            return Network.call(command);
        } catch (DeviceException e) {
            throw new BluetoothException(e.getMessage(), e);
        }
    }

    private static String status(String key) {
        try {
            return Network.getStatus(key);
        } catch (DeviceException e) {
            throw new BluetoothException(e.getMessage(), e);
        }
    }

    private static Collection<RemoteBTDevice> devices(List<String[]> rows, boolean onlyPaired) {
        Collection<RemoteBTDevice> result = new ArrayList<RemoteBTDevice>();
        for (String[] row : rows)
            if (!onlyPaired || row[2].equals("1"))
                result.add(new RemoteBTDevice(row[1], Bluetooth.getAddress(row[0]), 0));
        return result;
    }

    /**
     * Search for and return a list of Bluetooth devices. Bluetooth is turned on
     * when needed.
     * @return The found devices.
     */
    public Collection<RemoteBTDevice> search() {
        setPower(true);
        return devices(call("bt", "scan"), false);
    }

    /**
     * Return a list of the devices we are paired with
     * @return the list of paired devices
     */
    public Collection<RemoteBTDevice> getPairedDevices() {
        return devices(call("bt", "list"), true);
    }

    public void setPower(boolean on) {
        if (status("bt.on").equals("1") != on)
            call("bt", "enable", on ? "on" : "off");
    }

    public static boolean isPowerOn() {
        return status("bt.on").equals("1");
    }

    public void setVisibility(boolean visible) {
        call("bt", "visible", visible ? "on" : "off");
    }

    public boolean getVisibility() {
        return status("bt.visible").equals("1");
    }

    public String getBluetoothAddress() {
        return status("bt.address");
    }

    public String getFriendlyName() {
        return status("bt.name");
    }

    public void setFriendlyName(String name) {
        call("bt", "name", name);
    }

    /** Pairs with a device. The codes are compared on the display of the brick. */
    public void pair(String deviceAddress) {
        call("bt", "pair", deviceAddress);
    }

    /** Pairs with an old device that asks for a PIN, like the NXT. */
    public void authenticate(String deviceAddress, String pin) {
        call("bt", "pair", deviceAddress, pin);
    }

    /**
     * Connects to a device that is already paired.
     * @return "network" when the device shares its internet, "serial" for a serial line
     */
    public String connect(String deviceAddress) {
        return call("bt", "connect", deviceAddress).get(0)[0];
    }

    public void disconnect(String deviceAddress) {
        call("bt", "disconnect", deviceAddress);
    }

    /** Disconnects everything. */
    public void disconnect() {
        for (String[] row : call("bt", "list"))
            if (row.length > 3 && row[3].equals("1"))
                disconnect(row[0]);
    }

    /** Forgets a paired device. */
    public void removeDevice(String deviceAddress) {
        call("bt", "forget", deviceAddress);
    }
}
