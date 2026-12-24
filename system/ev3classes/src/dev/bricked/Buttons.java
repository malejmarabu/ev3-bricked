package dev.bricked;

import dev.bricked.internal.io.Core;
import java.util.ArrayList;
import java.util.List;
import java.util.function.BiConsumer;

/** Buttons of the brick. */
public final class Buttons {
    private static final Button[] ALL = Button.values();

    private Buttons() {}

    /** The pressed buttons. */
    public static List<Button> getPressed() {
        int mask = Core.buttonGetPressed();
        List<Button> result = new ArrayList<>();
        for (Button b : ALL)
            if ((mask >> b.ordinal() & 1) != 0) result.add(b);
        return result;
    }

    /** Is the button pressed? */
    public static boolean isPressed(Button button) { return (Core.buttonGetPressed() >> button.ordinal() & 1) != 0; }

    /** Waits for the next press and returns the button. */
    public static Button await() { return await(0); }

    /** Waits for the next press and returns the button, null when the time is up (0 = no limit). */
    public static Button await(int timeoutMs) {
        int button = Core.buttonWait(timeoutMs);
        return button < 0 ? null : ALL[button];
    }

    /** Calls callback(button, pressed) from another thread. */
    public static void onEvent(BiConsumer<Button, Boolean> callback) {
        Background.repeat(() -> {
            int event = Core.buttonWaitEvent(0);
            callback.accept(ALL[event & 15], event >= 16);
        });
    }
}
