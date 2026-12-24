package dev.bricked;

/** USB connection with a computer. */
public final class Usb {
    private Usb() {}

    /** auto, ncm, rndis, serial or off */
    public static String getMode() { return Network.getStatus("usb.mode"); }

    /** Changes the mode: auto, ncm, rndis, serial or off. */
    public static void setMode(String mode) { Network.call("usb", "mode", mode); }

    /** Is a computer connected? */
    public static boolean isConnected() { return Network.getStatus("usb.state").equals("connected"); }
}
