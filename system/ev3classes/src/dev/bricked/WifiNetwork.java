package dev.bricked;

/** Network that was found by Wifi.scan(). */
public final class WifiNetwork {
    /** Name of the network. */
    public final String name;
    /** dBm */
    public final int signal;
    /** Does it need a password? */
    public final boolean secured;
    /** Does the brick know the password? */
    public final boolean saved;
    /** Is the brick in this network? */
    public final boolean connected;

    WifiNetwork(String[] row) {
        name = row[0];
        signal = Integer.parseInt(row[1]);
        secured = row[2].equals("1");
        saved = row[3].equals("1");
        connected = row[4].equals("1");
    }

    @Override
    public String toString() { return name; }
}
