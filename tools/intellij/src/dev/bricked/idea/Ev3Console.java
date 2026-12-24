package dev.bricked.idea;

import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.intellij.execution.ExecutionException;
import com.intellij.execution.RunContentExecutor;
import com.intellij.execution.configurations.GeneralCommandLine;
import com.intellij.execution.process.OSProcessHandler;
import com.intellij.execution.process.ProcessEvent;
import com.intellij.execution.process.ProcessListener;
import com.intellij.execution.process.ProcessOutputTypes;
import com.intellij.notification.NotificationAction;
import com.intellij.notification.NotificationGroupManager;
import com.intellij.notification.NotificationType;
import com.intellij.openapi.application.ApplicationManager;
import com.intellij.openapi.fileEditor.FileEditorManager;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.util.Key;
import com.intellij.openapi.vfs.LocalFileSystem;
import com.intellij.openapi.vfs.VirtualFile;
import org.jetbrains.annotations.NotNull;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

/**
 * A program of the brick in the window Run: its output, and lines that the user writes for it. When the connection is lost,
 * the program goes on and the tool finds it again. Stop and a closed tab end the program.
 */
final class Ev3Console extends OSProcessHandler {
    private Ev3Console(GeneralCommandLine line) throws ExecutionException {
        super(line);
    }

    /** @param local program on this computer, its data are downloaded next to it. Null when it is only on the brick. */
    static Ev3Console start(Project project, String local, String command, List<String> arguments) throws ExecutionException {
        final Path report;
        try {
            report = Files.createTempFile("ev3-", ".json");
        } catch (IOException e) {
            throw new ExecutionException(e);
        }
        final GeneralCommandLine line = Tool.command(command, "--console", "dumb", "--report", report.toString());
        line.addParameters(arguments);
        final Ev3Console console = new Ev3Console(line);
        console.addProcessListener(new ProcessListener() {
            @Override
            public void processTerminated(@NotNull ProcessEvent event) {
                try {
                    final String text = Files.readString(report);
                    Files.delete(report);
                    if (!text.isEmpty()) offer(project, local, JsonParser.parseString(text).getAsJsonObject());
                } catch (IOException ignored) {
                    // the program did not start
                }
                Ev3Window.refreshLater(project);
            }
        });
        return console;
    }

    @Override
    public void notifyTextAvailable(@NotNull String text, @NotNull Key type) {
        // Errors of the program come with its output. These are messages of the tool and the compiler.
        super.notifyTextAvailable(text, type == ProcessOutputTypes.STDERR && !text.contains("error") && !text.startsWith("ev3:")
            ? ProcessOutputTypes.SYSTEM : type);
    }

    /** Without a run configuration: a program that is on the brick, or the one that runs now. For the UI thread. */
    static void open(Project project, String title, String command, String... arguments) {
        final Ev3Console console;
        try {
            console = start(project, null, command, List.of(arguments));
        } catch (ExecutionException e) {
            Tool.error(project, e.getMessage());
            return;
        }
        new RunContentExecutor(project, console).withTitle(title)
            .withRerun(() -> open(project, title, command, arguments))
            .withStop(console::destroyProcess, () -> !console.isProcessTerminated())
            .run();
    }

    /** Files that a program has written stay on the brick. Here they can be copied. */
    static void offer(Project project, String local, JsonObject result) {
        final List<String> files = result.getAsJsonArray("files").asList().stream().map(JsonElement::getAsString).toList();
        if (files.isEmpty()) return;
        final String brick = result.has("brick") && !result.get("brick").isJsonNull() ? result.get("brick").getAsString() : "";
        final String names = String.join(", ", files.subList(0, Math.min(3, files.size()))) + (files.size() > 3 ? " and " + (files.size() - 3) + " more" : "");
        NotificationGroupManager.getInstance().getNotificationGroup("EV3")
            .createNotification("EV3", "The program has written " + names + ".", NotificationType.INFORMATION)
            .addAction(NotificationAction.createSimpleExpiring("Download", () ->
                ApplicationManager.getApplication().executeOnPooledThread(() -> download(project, local, brick, files))))
            .notify(project);
    }

    private static void download(Project project, String local, String brick, List<String> files) {
        final Path near = local == null ? Path.of(project.getBasePath() == null ? System.getProperty("user.home") : project.getBasePath())
            : Files.isDirectory(Path.of(local)) ? Path.of(local) : Path.of(local).toAbsolutePath().getParent();
        try {
            Path to = null;
            for (String f : files) {
                to = near.resolve("ev3-data");
                for (String part : f.split("/")) if (!part.isEmpty() && !part.equals("..")) to = to.resolve(part);
                Files.createDirectories(to.getParent());
                final List<String> words = new ArrayList<>(List.of("get"));
                if (!brick.isEmpty()) words.addAll(List.of("--brick", brick));
                words.addAll(List.of(f, to.toString()));
                Tool.run(words.toArray(String[]::new));
            }
            final VirtualFile last = LocalFileSystem.getInstance().refreshAndFindFileByNioFile(to);
            if (last == null) return;
            last.refresh(false, false);
            if (files.size() == 1) ApplicationManager.getApplication().invokeLater(() -> {
                if (!project.isDisposed() && last.isValid()) FileEditorManager.getInstance(project).openFile(last, true);
            });
        } catch (ExecutionException | IOException e) {
            Tool.error(project, e.getMessage());
        }
    }
}
