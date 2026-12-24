package dev.bricked;

/** Somebody who wants to pair with the brick. */
public final class PairingRequest {
    /** Name of the device. */
    public final String name;
    /** The same code must be on both devices. */
    public final String code;

    PairingRequest(String name, String code) {
        this.name = name;
        this.code = code;
    }
}
