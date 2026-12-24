package dev.bricked.remote.nxt;

import java.io.IOException;
import java.io.OutputStream;

/**
 * Implements an OutputStream over NXT connections.
 *
 */
public class NXTOutputStream extends OutputStream {
	private byte[] buffer;
	private int numBytes = 0;
	private NXTConnection conn = null;
	
	NXTOutputStream(NXTConnection conn, int buffSize)
	{
		this.conn = conn;
        buffer = new byte[buffSize];
	}
	
	private boolean closed = false;

	private void checkClosed() throws IOException {
		if (closed) {
			throw new IOException("Stream is closed");
		}
	}
	
    @Override
	public synchronized void write(int b) throws IOException {
    	checkClosed();
    	if (numBytes >= buffer.length) {
    		flush();
    	}
    	buffer[numBytes] = (byte) b;
    	numBytes++;  	
    }
    
    @Override
    public synchronized void write(byte[] b, int off, int len) throws IOException {
    	checkClosed();
    	if (b == null) {
    		throw new NullPointerException();
    	} else if ((off < 0) || (off > b.length) || (len < 0) ||
    			((off + len) > b.length) || ((off + len) < 0)) {
    		throw new IndexOutOfBoundsException();
    	} else if (len == 0) {
    		return;
    	}

    	if (len >= buffer.length) {
    		flush();
    		while (len > 0) {
    			int chunk = Math.min(len, buffer.length);
    			System.arraycopy(b, off, buffer, 0, chunk);
    			if (conn.write(buffer, chunk) < 0) throw new IOException("Write failed");
    			off += chunk;
    			len -= chunk;
    		}
    		return;
    	}

    	if (numBytes + len > buffer.length) {
    		flush();
    	}
    	System.arraycopy(b, off, buffer, numBytes, len);
    	numBytes += len;
    }
    
    @Override
	public synchronized void flush() throws IOException {
		checkClosed();
		if (numBytes > 0) {
			if (conn.write(buffer, numBytes) < 0) throw new IOException("Write failed");
			numBytes = 0;
		}
	}
    
    @Override
    public synchronized void close() throws IOException {
    	if (!closed) {
    		try {
    			flush();
    		} finally {
    			closed = true;
    		}
    	}
    }
}
