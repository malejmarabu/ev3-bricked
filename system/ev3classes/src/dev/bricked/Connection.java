package dev.bricked;

import dev.bricked.internal.io.Core;

/**
 * Text messages between bricks and computers. One message is one line, so a computer needs
 * only a common TCP socket. Made by Network.connect(), Network.accept() and
 * Bluetooth.openSerial().
 */
public final class Connection implements AutoCloseable {
    private final int number;

    Connection(int number) { this.number = number; }

    /** False when the connection has ended. */
    public boolean isOpen() { return Core.netIsOpen(number); }

    /** Address of the other side. */
    public String getAddress() { return Core.netGetAddress(number); }

    /** Sends a message of one line. */
    public void send(String text) { Core.netSend(number, text); }

    /** Waits for a message. */
    public boolean await() { return await(0); }

    /** Waits for a message. False when the time is up (0 = no limit). */
    public boolean await(int timeoutMs) { return Core.netWait(number, timeoutMs); }

    /** Waits for the next message. */
    public String receive() { return receive(0); }

    /**
     * The next message, null when the time is up (0 = no limit). DeviceException when the
     * other side has closed the connection.
     */
    public String receive(int timeoutMs) { return await(timeoutMs) ? Core.netReceive(number) : null; }

    @Override
    public void close() { Core.netClose(number); }
}
