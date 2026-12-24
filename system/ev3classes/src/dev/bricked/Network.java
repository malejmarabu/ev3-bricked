package dev.bricked;

import dev.bricked.internal.io.Core;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/** Network of the brick: Wi-Fi, USB and Bluetooth together. */
public final class Network {
    /** Port for connect() and accept(). */
    public static final int PORT = 5000;

    private Network() {}

    /**
     * Sends a command of the network service, e.g. call("wifi", "connect", "Home", "password").
     * Run "ev3net help" on the brick for the list.
     *
     * @return lines of the answer, every line divided into its columns
     */
    public static List<String[]> call(String... command) {
        StringBuilder request = new StringBuilder();
        for (String word : command) {
            if (request.length() > 0) request.append('\t');
            request.append(word.replace('\t', ' '));
        }
        List<String[]> rows = new ArrayList<>();
        for (String line : Core.netCall(request.toString()).split("\n"))
            if (!line.isEmpty()) rows.add(line.split("\t", -1));
        return rows;
    }

    /** Everything about the network, the keys are like "net.ip" or "wifi.state". */
    public static Map<String, String> getStatus() {
        Map<String, String> result = new LinkedHashMap<>();
        for (String[] row : call("status"))
            if (row.length > 1) result.put(row[0], row[1]);
        return result;
    }

    /** One value of the status, an empty text when it is missing. */
    public static String getStatus(String key) {
        String value = getStatus().get(key);
        return value == null ? "" : value;
    }

    static String orNull(String key) {
        String value = getStatus(key);
        return value.isEmpty() ? null : value;
    }

    /** IP address or null. */
    public static String getAddress() { return orNull("net.ip"); }

    /** Has the brick an address? */
    public static boolean isConnected() { return getAddress() != null; }

    /** Other computers see the brick as &lt;name&gt;.local. */
    public static String getName() { return getStatus("host.name"); }

    /** Changes the name of the brick. */
    public static void setName(String name) { call("host", "name", name); }

    /** The Wi-Fi gets its address from the router. */
    public static void useDhcp() { call("ip", "dhcp"); }

    /** Permanent address of the Wi-Fi. */
    public static void setAddress(String address, String netmask, String gateway, String dns) {
        call("ip", "static", address, netmask, gateway, dns);
    }

    /** Permanent address of the Wi-Fi. */
    public static void setAddress(String address, String netmask, String gateway) { setAddress(address, netmask, gateway, ""); }

    /** Permanent address of the Wi-Fi. */
    public static void setAddress(String address, String netmask) { setAddress(address, netmask, ""); }

    /** Connects to a program on a brick or a computer, e.g. connect("ev3.local"). */
    public static Connection connect(String host, int port, int timeoutMs) {
        return new Connection(Core.netConnect(host, port, timeoutMs));
    }

    /** Connects to a program on a brick or a computer, waits at most 10 seconds. */
    public static Connection connect(String host, int port) { return connect(host, port, 10000); }

    /** Connects to the port 5000 of a brick or a computer. */
    public static Connection connect(String host) { return connect(host, PORT); }

    /** Waits until somebody connects. Null when the time is up (0 = no limit). */
    public static Connection accept(int port, int timeoutMs) {
        int number = Core.netAccept(port, timeoutMs);
        return number < 0 ? null : new Connection(number);
    }

    /** Waits until somebody connects. */
    public static Connection accept(int port) { return accept(port, 0); }

    /** Waits until somebody connects to the port 5000. */
    public static Connection accept() { return accept(PORT); }
}
