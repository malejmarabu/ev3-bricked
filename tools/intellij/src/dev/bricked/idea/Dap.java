package dev.bricked.idea;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.intellij.execution.ExecutionException;
import com.intellij.execution.process.ProcessHandler;
import com.intellij.execution.process.ProcessOutputTypes;
import com.intellij.openapi.application.ApplicationManager;
import org.jetbrains.annotations.NotNull;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Map;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ConcurrentHashMap;
import java.util.function.Consumer;

/** Client of the Debug Adapter Protocol. The other side is "ev3 dap", which knows Python, Java and C++. */
final class Dap extends ProcessHandler {
    private final Process process;
    private final Map<Integer, CompletableFuture<JsonObject>> waiting = new ConcurrentHashMap<>();
    private final Consumer<JsonObject> events;
    private int number;
    private volatile int exitCode = 1;
    /** The program has ended or the brick is gone. Answers that come later are not interesting. */
    volatile boolean over;

    Dap(Consumer<JsonObject> events) throws ExecutionException {
        this.events = events;
        try {
            process = Tool.command("dap").toProcessBuilder().redirectError(Tool.LOG).start();
        } catch (IOException e) {
            throw new ExecutionException(e);
        }
    }

    void listen() {
        ApplicationManager.getApplication().executeOnPooledThread(this::read);
    }

    private void read() {
        try (InputStream in = new BufferedInputStream(process.getInputStream())) {
            while (true) {
                int size = -1;
                for (String line; !(line = line(in)).isEmpty(); )
                    if (line.regionMatches(true, 0, "Content-Length:", 0, 15)) size = Integer.parseInt(line.substring(15).strip());
                final JsonObject m = JsonParser.parseString(new String(in.readNBytes(size), StandardCharsets.UTF_8)).getAsJsonObject();
                if (m.get("type").getAsString().equals("response")) answered(m);
                else event(m);
            }
        } catch (IOException | RuntimeException ended) {
            // the end of the adapter
        }
        waiting.values().forEach(f -> f.completeExceptionally(new IOException("the debugger has ended")));
        process.destroy();
        notifyProcessTerminated(exitCode);
    }

    private static String line(InputStream in) throws IOException {
        final StringBuilder line = new StringBuilder();
        for (int c; (c = in.read()) != '\n'; ) {
            if (c < 0) throw new IOException("end");
            if (c != '\r') line.append((char) c);
        }
        return line.toString();
    }

    private void answered(JsonObject m) {
        final CompletableFuture<JsonObject> f = waiting.remove(m.get("request_seq").getAsInt());
        if (f == null) return;
        if (m.get("success").getAsBoolean()) f.complete(m.has("body") && m.get("body").isJsonObject() ? m.getAsJsonObject("body") : new JsonObject());
        else f.completeExceptionally(new IOException(m.has("message") ? m.get("message").getAsString() : "error"));
    }

    private void event(JsonObject m) {
        final JsonObject body = m.has("body") ? m.getAsJsonObject("body") : new JsonObject();
        switch (m.get("event").getAsString()) {
            case "output" -> notifyTextAvailable(body.get("output").getAsString(), switch (body.has("category") ? body.get("category").getAsString() : "") {
                case "stdout" -> ProcessOutputTypes.STDOUT;
                case "stderr" -> ProcessOutputTypes.STDERR;
                default -> ProcessOutputTypes.SYSTEM;
            });
            case "exited" -> {
                over = true;
                exitCode = body.get("exitCode").getAsInt();
            }
            case "terminated" -> ask("disconnect", new JsonObject()).whenComplete((r, e) -> process.destroy());
            default -> events.accept(m);
        }
    }

    CompletableFuture<JsonObject> ask(String command, JsonObject arguments) {
        final CompletableFuture<JsonObject> answer = new CompletableFuture<>();
        final JsonObject m = new JsonObject();
        m.addProperty("type", "request");
        m.addProperty("command", command);
        m.add("arguments", arguments);
        synchronized (this) {
            m.addProperty("seq", ++number);
            waiting.put(number, answer);
            final byte[] data = m.toString().getBytes(StandardCharsets.UTF_8);
            try {
                final OutputStream out = process.getOutputStream();
                out.write(("Content-Length: " + data.length + "\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
                out.write(data);
                out.flush();
            } catch (IOException e) {
                waiting.remove(number);
                answer.completeExceptionally(e);
            }
        }
        return answer;
    }

    @Override
    protected void destroyProcessImpl() {
        ask("terminate", new JsonObject());
        ApplicationManager.getApplication().executeOnPooledThread(() -> { // when it does not answer
            try {
                if (!process.waitFor(5, java.util.concurrent.TimeUnit.SECONDS)) process.destroy();
            } catch (InterruptedException e) {
                process.destroy();
            }
        });
    }

    @Override
    protected void detachProcessImpl() {
        destroyProcessImpl();
    }

    @Override
    public boolean detachIsDefault() {
        return false;
    }

    /** Lines that the user writes in the console go to the program. */
    @Override
    public @NotNull OutputStream getProcessInput() {
        return new ByteArrayOutputStream() {
            @Override
            public synchronized void flush() {
                final String text = toString(StandardCharsets.UTF_8);
                final int end = text.lastIndexOf('\n');
                if (end < 0) return;
                reset();
                writeBytes(text.substring(end + 1).getBytes(StandardCharsets.UTF_8));
                for (String line : text.substring(0, end).split("\r?\n", -1)) {
                    final JsonObject a = new JsonObject();
                    a.addProperty("expression", line);
                    a.addProperty("context", "repl");
                    ask("evaluate", a);
                }
            }
        };
    }
}
