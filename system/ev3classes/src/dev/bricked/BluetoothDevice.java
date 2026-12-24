package dev.bricked;

/** Device that was found by Bluetooth.scan(). */
public final class BluetoothDevice {
    /** Address like 00:16:53:01:02:03. */
    public final String address;
    /** Name of the device. */
    public final String name;
    /** Is it paired with the brick? */
    public final boolean paired;
    /** Is it connected? */
    public final boolean connected;
    /** dBm, 0 = not known */
    public final int signal;
    /** like "computer" or "phone" */
    public final String kind;
    /** shares its network */
    public final boolean network;

    BluetoothDevice(String[] row) {
        address = row[0];
        name = row[1];
        paired = row[2].equals("1");
        connected = row[3].equals("1");
        signal = Integer.parseInt(row[4]);
        kind = row[5];
        network = row[6].equals("1");
    }

    @Override
    public String toString() { return name; }
}
