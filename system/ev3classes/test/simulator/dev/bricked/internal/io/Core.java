package dev.bricked.internal.io;

import java.nio.charset.StandardCharsets;

/** The part of the generated Core that the samples use on a computer. */
public final class Core {
    public static String netCall(String request) {
        return new String(EV3NativeBridge.netCall(request.getBytes(StandardCharsets.UTF_8)), StandardCharsets.UTF_8);
    }
}
