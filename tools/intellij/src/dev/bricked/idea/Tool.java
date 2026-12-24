package dev.bricked.idea;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.intellij.execution.ExecutionException;
import com.intellij.execution.configurations.GeneralCommandLine;
import com.intellij.execution.process.ProcessOutput;
import com.intellij.execution.util.ExecUtil;
import com.intellij.ide.util.PropertiesComponent;
import com.intellij.notification.NotificationGroupManager;
import com.intellij.notification.NotificationType;
import com.intellij.openapi.application.ApplicationManager;
import com.intellij.openapi.application.PathManager;
import com.intellij.openapi.progress.ProgressIndicator;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.util.SystemInfo;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.util.List;
import java.util.function.Consumer;

/** The tool ev3 (ev3.pyz), which is inside of the plugin and does all the work. */
public final class Tool {
    static final String PYTHON = "ev3.python";
    /** Messages of the tool. Redirect.DISCARD would make a real file NUL when IDEA was started in a folder of WSL. */
    static final ProcessBuilder.Redirect LOG = ProcessBuilder.Redirect.appendTo(new File(PathManager.getLogPath(), "ev3-tool.log"));
    private static volatile List<String> python;

    private Tool() {}

    static void forgetPython() {
        python = null;
    }

    private static List<String> python() throws ExecutionException {
        if (python != null) return python;
        final String chosen = PropertiesComponent.getInstance().getValue(PYTHON, "");
        final List<List<String>> tries = !chosen.isBlank() ? List.of(List.of(chosen))
            : SystemInfo.isWindows ? List.of(List.of("py", "-3"), List.of("python"), List.of("python3"))
            : List.of(List.of("python3"), List.of("python"));
        for (List<String> t : tries) {
            try {
                final GeneralCommandLine line = new GeneralCommandLine(t);
                line.addParameters("-c", "import sys; sys.exit(sys.version_info < (3, 9))");
                if (ExecUtil.execAndGetOutput(line, 10000).getExitCode() == 0) return python = t;
            } catch (ExecutionException ignored) {
                // the next one
            }
        }
        throw new ExecutionException("Python 3.9 or newer was not found. Install it from python.org or set it in Settings | Tools | EV3.");
    }

    public static GeneralCommandLine command(String... arguments) throws ExecutionException {
        final Path jar = Path.of(PathManager.getJarPathForClass(Tool.class));
        final GeneralCommandLine line = new GeneralCommandLine(python());
        line.addParameter(jar.resolveSibling("ev3.pyz").toString());
        line.addParameters(arguments);
        line.setCharset(StandardCharsets.UTF_8);
        return line;
    }

    /** Output of a command. Not for the UI thread. */
    public static String run(String... arguments) throws ExecutionException {
        final ProcessOutput out = ExecUtil.execAndGetOutput(command(arguments)); // without a limit, a big file takes long over Bluetooth
        if (out.getExitCode() == 0) return out.getStdout();
        final String text = out.getStderr().strip().replaceFirst("(?m)^ev3: ", "");
        throw new ExecutionException(text.isEmpty() ? "ev3 " + arguments[0] + ": " + out.getExitCode() : text);
    }

    /** A long command with --json, which prints its steps. Returns the last one. */
    static JsonObject steps(ProgressIndicator indicator, String installing, String... arguments) throws ExecutionException {
        try {
            final Process process = command(arguments).toProcessBuilder().start();
            process.getOutputStream().close();
            JsonObject last = new JsonObject();
            try (BufferedReader in = new BufferedReader(new InputStreamReader(process.getInputStream(), StandardCharsets.UTF_8))) {
                for (String l; (l = in.readLine()) != null; ) {
                    if (!l.startsWith("{")) continue;
                    last = JsonParser.parseString(l).getAsJsonObject();
                    final String step = last.get("step").getAsString();
                    final int percent = last.get("percent").getAsInt();
                    indicator.setIndeterminate(step.equals("installing"));
                    indicator.setText(step.equals("installing") ? installing : step + " " + percent + " %");
                    if (!step.equals("installing")) indicator.setFraction(percent / 100.0);
                }
            }
            final String errors = new String(process.getErrorStream().readAllBytes(), StandardCharsets.UTF_8).strip();
            final int code = process.waitFor();
            if (code != 0) throw new ExecutionException(errors.isEmpty() ? "ev3 " + arguments[0] + ": " + code : errors.replaceFirst("(?m)^ev3: ", ""));
            return last;
        } catch (IOException | InterruptedException e) {
            throw new ExecutionException(String.valueOf(e.getMessage()), e);
        }
    }

    /** Runs a command in the background, then done in the UI thread. */
    public static void later(Project project, Consumer<String> done, String... arguments) {
        ApplicationManager.getApplication().executeOnPooledThread(() -> {
            try {
                final String out = run(arguments);
                if (done != null) ApplicationManager.getApplication().invokeLater(() -> done.accept(out));
            } catch (ExecutionException e) {
                error(project, e.getMessage());
            }
        });
    }

    /** The same without a message: for the view of the brick, which shows by itself that the brick is gone. */
    static void quietly(Consumer<String> done, String... arguments) {
        ApplicationManager.getApplication().executeOnPooledThread(() -> {
            try {
                final String out = run(arguments);
                if (done != null) ApplicationManager.getApplication().invokeLater(() -> done.accept(out));
            } catch (ExecutionException e) {
                com.intellij.openapi.diagnostic.Logger.getInstance(Tool.class).info(arguments[0] + ": " + e.getMessage());
            }
        });
    }

    static void error(Project project, String text) {
        NotificationGroupManager.getInstance().getNotificationGroup("EV3").createNotification("EV3", text, NotificationType.ERROR).notify(project);
    }

    /** A command that never ends and prints a JSON object on every line. */
    public static final class Follow {
        private final Consumer<JsonObject> consumer;
        private final String[] arguments;
        private Process process;
        private volatile boolean stopped;

        public Follow(Consumer<JsonObject> consumer, String... arguments) {
            this.consumer = consumer;
            this.arguments = arguments;
            ApplicationManager.getApplication().executeOnPooledThread(this::loop);
        }

        private void loop() {
            while (true) {
                try {
                    synchronized (this) {
                        if (stopped) return;
                        process = command(arguments).toProcessBuilder().redirectError(LOG).start();
                    }
                    process.getOutputStream().close();
                    try (BufferedReader in = new BufferedReader(new InputStreamReader(process.getInputStream(), StandardCharsets.UTF_8))) {
                        for (String line; (line = in.readLine()) != null; ) {
                            if (!line.startsWith("{")) continue;
                            final JsonObject value = JsonParser.parseString(line).getAsJsonObject();
                            if (value.has("error")) continue; // the brick is gone, the status says it
                            ApplicationManager.getApplication().invokeLater(() -> {
                                if (!stopped) consumer.accept(value);
                            }, com.intellij.openapi.application.ModalityState.any());
                        }
                    }
                } catch (ExecutionException | IOException ignored) {
                    // no Python or no brick, it is tried again
                }
                synchronized (this) {
                    if (stopped) return;
                    try {
                        wait(3000);
                    } catch (InterruptedException e) {
                        return;
                    }
                }
            }
        }

        public synchronized void stop() {
            stopped = true;
            if (process != null) {
                process.descendants().forEach(ProcessHandle::destroy);
                process.destroy();
            }
            notifyAll();
        }
    }
}
