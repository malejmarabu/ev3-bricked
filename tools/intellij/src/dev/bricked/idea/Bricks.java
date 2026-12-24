package dev.bricked.idea;

import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.intellij.openapi.Disposable;
import com.intellij.openapi.util.Disposer;

import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

/** Which bricks are connected. Asks only while somebody listens. For the UI thread. */
final class Bricks {
    private static final List<Runnable> listeners = new CopyOnWriteArrayList<>();
    private static JsonObject state = new JsonObject();
    private static Tool.Follow follow;

    private Bricks() {}

    static void listen(Disposable parent, Runnable listener) {
        listeners.add(listener);
        if (follow == null) follow = new Tool.Follow(s -> {
            state = s;
            listeners.forEach(Runnable::run);
        }, "status", "--follow", "--json");
        Disposer.register(parent, () -> {
            listeners.remove(listener);
            if (listeners.isEmpty() && follow != null) {
                follow.stop();
                follow = null;
            }
        });
    }

    static List<JsonObject> all() {
        return state.has("bricks") ? state.getAsJsonArray("bricks").asList().stream().map(JsonElement::getAsJsonObject).toList() : List.of();
    }

    static JsonObject current() {
        return all().stream().filter(b -> b.get("current").getAsBoolean()).findFirst().orElse(null);
    }

    static String describe(JsonObject brick) {
        if (brick == null) return "not connected";
        return brick.get("name").getAsString() + ": " + switch (brick.get("transport").getAsString()) {
            case "usb" -> "USB cable";
            case "wifi" -> "Wi-Fi";
            default -> "Bluetooth";
        } + (brick.has("battery") && !brick.get("battery").isJsonNull() ? ", battery " + brick.get("battery").getAsInt() + " %" : "");
    }
}
