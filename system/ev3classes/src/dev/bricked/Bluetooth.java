package dev.bricked;

import dev.bricked.internal.io.Core;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** Bluetooth of the brick. */
public final class Bluetooth {
    private Bluetooth() {}

    /** Does Bluetooth work? */
    public static boolean isAvailable() { return !Network.getStatus("bt.state").equals("missing"); }

    /** Is Bluetooth on? */
    public static boolean isEnabled() { return Network.getStatus("bt.on").equals("1"); }

    /** Turns Bluetooth on or off. */
    public static void setEnabled(boolean on) { Network.call("bt", "enable", on ? "1" : "0"); }

    /** Can other devices find the brick? */
    public static boolean isVisible() { return Network.getStatus("bt.visible").equals("1"); }

    /** Shows the brick to other devices. */
    public static void setVisible(boolean on) { Network.call("bt", "visible", on ? "1" : "0"); }

    /** Is a device connected? */
    public static boolean isConnected() { return Network.getStatus("bt.state").equals("connected"); }

    /** Name that other devices see. */
    public static String getName() { return Network.getStatus("bt.name"); }

    /** Changes the name. */
    public static void setName(String name) { Network.call("bt", "name", name); }

    /** Address of the brick, like 00:16:53:01:02:03. */
    public static String getAddress() { return Network.getStatus("bt.address"); }

    private static List<BluetoothDevice> list(String... command) {
        List<BluetoothDevice> result = new ArrayList<>();
        for (String[] row : Network.call(command)) result.add(new BluetoothDevice(row));
        return result;
    }

    /** Searches for devices. */
    public static List<BluetoothDevice> scan(int seconds) {
        return list("bt", "scan", String.valueOf(seconds));
    }

    /** Searches for devices for 11 seconds. */
    public static List<BluetoothDevice> scan() { return scan(11); }

    /** The known devices, without searching. */
    public static List<BluetoothDevice> getDevices() { return list("bt", "list"); }

    /** A PIN is needed only by old devices, like the NXT. */
    public static void pair(String address, String pin) {
        Network.call("bt", "pair", address, pin);
    }

    /** Pairs with a device. */
    public static void pair(String address) { pair(address, ""); }

    /** Who wants to pair with the brick and the code to compare, or null. */
    public static PairingRequest getPairingRequest() {
        Map<String, String> status = Network.getStatus();
        String name = status.get("bt.request");
        return name == null || name.isEmpty() ? null : new PairingRequest(name, status.get("bt.code"));
    }

    /** Answer to getPairingRequest(). */
    public static void answer(boolean accept) { Network.call("bt", "answer", accept ? "1" : "0"); }

    /** The service is "network", "serial" or empty for the first one that the device has. Returns the one that is used. */
    public static String connect(String address, String service) {
        return Network.call("bt", "connect", address, service).get(0)[0];
    }

    /** Connects to the first service that the device has, its network or serial port. */
    public static String connect(String address) { return connect(address, ""); }

    /** Ends the connection. */
    public static void disconnect(String address) { Network.call("bt", "disconnect", address); }

    /** Removes the pairing. */
    public static void forget(String address) { Network.call("bt", "forget", address); }

    /** Connection over the serial port of the connected device. */
    public static Connection openSerial() { return new Connection(Core.netOpenSerial()); }
}
