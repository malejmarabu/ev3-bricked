package dev.bricked;

import java.util.ArrayList;
import java.util.List;

/** Wi-Fi of the brick, with an adapter in the USB port. */
public final class Wifi {
    private Wifi() {}

    /** Is an adapter connected? */
    public static boolean isAvailable() { return !Network.getStatus("wifi.state").equals("missing"); }

    /** Is the Wi-Fi on? */
    public static boolean isEnabled() { return Network.getStatus("wifi.on").equals("1"); }

    /** Turns the Wi-Fi on or off. */
    public static void setEnabled(boolean on) { Network.call("wifi", "enable", on ? "1" : "0"); }

    /** Is the brick in a network? */
    public static boolean isConnected() { return Network.getStatus("wifi.state").equals("connected"); }

    /** Name of the network or null. */
    public static String getNetwork() { return Network.orNull("wifi.ssid"); }

    /** IP address or null. */
    public static String getAddress() { return Network.orNull("wifi.ip"); }

    /** Searches for networks. */
    public static List<WifiNetwork> scan() {
        List<WifiNetwork> result = new ArrayList<>();
        for (String[] row : Network.call("wifi", "scan")) result.add(new WifiNetwork(row));
        return result;
    }

    /** Without a password a saved or an open network is used. */
    public static void connect(String name, String password) {
        Network.call("wifi", "connect", name, password);
    }

    /** Connects to a saved or an open network. */
    public static void connect(String name) { connect(name, ""); }

    /** Leaves the network. */
    public static void disconnect() { Network.call("wifi", "disconnect"); }

    /** Deletes a saved network. */
    public static void forget(String name) { Network.call("wifi", "forget", name); }
}
