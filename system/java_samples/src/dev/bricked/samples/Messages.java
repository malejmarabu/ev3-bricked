package dev.bricked.samples;

import dev.bricked.Button;
import dev.bricked.Buttons;
import dev.bricked.Connection;
import dev.bricked.Display;
import dev.bricked.Network;
import dev.bricked.Sound;
import dev.bricked.hardware.DeviceException;

/**
 * Receives messages from a computer or another brick and answers them.
 *
 * On a computer:  ncat ev3.local 5000
 * On a brick:     Network.connect("ev3.local").send("Hello");
 */
public class Messages {
    private static int y;

    private static void print(String text) {
        if (y > 110) y = 0;
        if (y == 0) Display.clear();
        Display.text(0, y, text);
        Display.update();
        y += 10;
    }

    public static void main(String[] args) {
        print("Waiting at " + Network.getName() + ".local");
        print("port " + Network.PORT + ", end with Back");
        while (!Buttons.isPressed(Button.BACK)) {
            Connection other = Network.accept(Network.PORT, 200);
            if (other == null) continue;
            print("> " + other.getAddress());
            try {
                while (!Buttons.isPressed(Button.BACK)) {
                    String text = other.receive(200);
                    if (text == null) continue;
                    print(text);
                    Sound.beep();
                    other.send("I have got: " + text);
                }
            } catch (DeviceException end) {
                print("< " + end.getMessage());
            }
            other.close();
        }
    }
}
