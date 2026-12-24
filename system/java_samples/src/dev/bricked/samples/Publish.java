package dev.bricked.samples;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

import dev.bricked.hardware.Button;
import dev.bricked.Network;
import dev.bricked.hardware.lcd.GraphicsLCD;
import dev.bricked.hardware.port.PortInfo;

/** Shows the sensors on a web page. Works over USB, Wi-Fi and Bluetooth. */
public class Publish {
    private static final int PORT = 8080;
    private static final String PAGE = "<!doctype html><meta charset=utf-8>"
            + "<meta name=viewport content='width=device-width'><title>EV3</title>"
            + "<style>body{font:1.3em sans-serif;margin:2em}td{padding:.3em 1em}</style>"
            + "<h1>EV3</h1><table id=t></table><script>"
            + "async function load(){try{const r=await fetch('values');t.replaceChildren(...(await r.json()).map(row=>{"
            + "const tr=document.createElement('tr');for(const c of row)tr.insertCell().textContent=c;return tr}))}"
            + "finally{setTimeout(load,300)}}load()</script>";

    public static void main(String[] args) throws IOException {
        GraphicsLCD lcd = Intro.show("Sensors on the web",
                "Shows the sensors on a web", "page for computers and", "phones in the same network.");
        final ServerSocket server = new ServerSocket(PORT);
        Thread thread = new Thread("web") {
            @Override
            public void run() {
                serve(server);
            }
        };
        thread.setDaemon(true);
        thread.start();

        lcd.drawString("Open in a browser:", 4, 20, 0);
        lcd.drawString("http://" + Network.getName() + ".local:" + PORT, 4, 40, 0);
        lcd.drawString("http://" + Network.getAddress() + ":" + PORT, 4, 56, 0);
        lcd.drawString("ESC exit", 4, 113, 0);
        lcd.refresh();
        Button.ESCAPE.waitForPress();
        server.close();
    }

    private static void serve(ServerSocket server) {
        while (!server.isClosed()) {
            try (Socket client = server.accept()) {
                client.setSoTimeout(2000);
                BufferedReader in = new BufferedReader(new InputStreamReader(client.getInputStream(), StandardCharsets.US_ASCII));
                String request = in.readLine();
                for (String line = request; line != null && !line.isEmpty(); )
                    line = in.readLine(); // the headers are not needed
                if (request == null)
                    continue;
                boolean values = request.startsWith("GET /values ");
                byte[] body = (values ? values() : PAGE).getBytes(StandardCharsets.UTF_8);
                String head = "HTTP/1.1 200 OK\r\nContent-Type: " + (values ? "application/json" : "text/html")
                        + "\r\nContent-Length: " + body.length + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
                client.getOutputStream().write(head.getBytes(StandardCharsets.US_ASCII));
                client.getOutputStream().write(body);
            } catch (IOException e) {
                // this client went away, the next one may come
            }
        }
    }

    /** A JSON list of rows: port, sensor, value. */
    private static String values() {
        StringBuilder json = new StringBuilder("[");
        for (int i = 1; i <= 4; i++) {
            PortInfo port = new PortInfo("S" + i);
            boolean connected = port.isConnected();
            json.append(i > 1 ? "," : "").append("[\"S").append(i).append("\",\"")
                    .append(connected ? port.getDriver() : "nothing").append("\",\"")
                    .append(connected ? port : "").append("\"]");
        }
        return json.append("]").toString();
    }
}
