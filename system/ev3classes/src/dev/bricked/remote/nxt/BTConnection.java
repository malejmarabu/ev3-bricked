package dev.bricked.remote.nxt;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;

import dev.bricked.hardware.Bluetooth;
import dev.bricked.hardware.BluetoothException;

/**
 * Serial line over Bluetooth. In the modes PACKET and LCP every message has its
 * length in front, like the NXT does it.
 */
public class BTConnection extends NXTConnection {
    /** The network service puts the connected line here. */
    static final File LINE = new File("/run/ev3/serial");

    private final String address;
    private final int mode;
    private final FileInputStream in;
    private final FileOutputStream out;
    private int left;       // bytes of the current message that were not read yet
    private boolean eof;

    BTConnection(String address, int mode) throws IOException {
        this.address = address;
        this.mode = mode;
        in = new FileInputStream(LINE);
        out = new FileOutputStream(LINE);
    }

    @Override
    public void close() throws IOException {
        eof = true;
        in.close();
        out.close();
        if (address == null) return;
        try {
            Bluetooth.getLocalDevice().disconnect(address);
        } catch (BluetoothException e) {
            // it is already gone
        }
    }

    @Override
    public int read(byte[] buf, int length) {
        return read(buf, length, true);
    }

    /** @return number of bytes, 0 when there is nothing to read, -1 at the end */
    @Override
    public synchronized int read(byte[] buf, int length, boolean wait) {
        if (eof) return -1;
        try {
            if (!wait && in.available() == 0) return 0;
            if (mode == RAW) return end(in.read(buf, 0, length));
            while (left == 0) {
                int low = in.read(), high = in.read();
                if (high < 0) return end(-1);
                left = low | high << 8;
            }
            int n = end(in.read(buf, 0, Math.min(length, left)));
            if (n > 0) left -= n;
            return n;
        } catch (IOException e) {
            return end(-1);    // the line ends with an error when the other side leaves
        }
    }

    private int end(int n) {
        if (n < 0) eof = true;
        return n;
    }

    @Override
    public synchronized int write(byte[] buffer, int numBytes) {
        try {
            if (mode == RAW) {
                out.write(buffer, 0, numBytes);
            } else {
                byte[] message = new byte[numBytes + 2];
                message[0] = (byte) numBytes;
                message[1] = (byte) (numBytes >> 8);
                System.arraycopy(buffer, 0, message, 2, numBytes);
                out.write(message);
            }
            return 0;
        } catch (IOException e) {
            return -2;
        }
    }
}
