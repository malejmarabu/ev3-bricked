package dev.bricked.idea;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.intellij.execution.ExecutionException;
import com.intellij.ide.BrowserUtil;
import com.intellij.ide.util.PropertiesComponent;
import com.intellij.notification.Notification;
import com.intellij.notification.NotificationAction;
import com.intellij.notification.NotificationGroupManager;
import com.intellij.notification.NotificationType;
import com.intellij.openapi.application.ApplicationManager;
import com.intellij.openapi.progress.ProgressIndicator;
import com.intellij.openapi.progress.Task;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.ui.Messages;
import org.jetbrains.annotations.NotNull;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** New versions of the system of the brick */
final class Updates {
    private static final String SKIP = "ev3.update.skip";
    private static final Set<String> looked = new HashSet<>();

    private Updates() {}

    /** Once for every brick that connects. For the UI thread. */
    static void look(Project project, JsonObject brick) {
        if (brick == null || !brick.has("os") || brick.get("os").isJsonNull() || !looked.add(brick.get("serial").getAsString())) return;
        check(project, brick, true);
    }

    static void check(Project project, JsonObject brick, boolean quiet) {
        final String serial = brick.get("serial").getAsString(), name = brick.get("name").getAsString();
        ApplicationManager.getApplication().executeOnPooledThread(() -> {
            final JsonObject found;
            try {
                found = JsonParser.parseString(Tool.run("update", "--check", "--json", "--brick", serial)).getAsJsonObject();
            } catch (ExecutionException e) {
                if (!quiet) Tool.error(project, e.getMessage());
                return;
            }
            final String source = found.get("source").getAsString();
            if (!found.get("available").getAsBoolean()) {
                if (!quiet) tell(project, source.isEmpty() ? "Choose the project on GitHub with the updates in Settings | Tools | EV3, or install a file."
                    : name + " has the newest version (" + found.get("installed").getAsString() + ").").notify(project);
                return;
            }
            final JsonObject release = found.getAsJsonObject("release");
            final String version = release.get("version").getAsString();
            if (quiet && version.equals(PropertiesComponent.getInstance().getValue(SKIP))) return;
            final Notification n = tell(project, name + ": version " + version + " of the system is available (now " + found.get("installed").getAsString() + ").");
            n.addAction(NotificationAction.createSimpleExpiring("Install…", () -> install(project, name, version, "--brick", serial)));
            n.addAction(NotificationAction.createSimple("What's new", () -> BrowserUtil.browse(release.get("page").getAsString())));
            n.addAction(NotificationAction.createSimpleExpiring("Skip this version", () -> PropertiesComponent.getInstance().setValue(SKIP, version)));
            n.notify(project);
        });
    }

    private static Notification tell(Project project, String text) {
        return NotificationGroupManager.getInstance().getNotificationGroup("EV3").createNotification("EV3", text, NotificationType.INFORMATION);
    }

    /** Asks first. */
    static void install(Project project, String name, String version, String... arguments) {
        if (Messages.showOkCancelDialog(project, "Install " + version + " on " + name + "?\n\nThe brick restarts. Your programs and settings stay. "
            + "When the new version does not work, the old one comes back.", "EV3", "Install", Messages.getCancelButton(), null) != Messages.OK) return;
        new Task.Backgroundable(project, "Updating " + name, false) {
            @Override
            public void run(@NotNull ProgressIndicator indicator) {
                try {
                    final List<String> line = new ArrayList<>(List.of("update", "--json", "--yes"));
                    line.addAll(List.of(arguments));
                    final JsonObject last = Tool.steps(indicator, "The brick installs it and restarts", line.toArray(String[]::new));
                    tell(project, name + " has version " + (last.has("version") ? last.get("version").getAsString() : version) + ".").notify(project);
                } catch (ExecutionException e) {
                    Tool.error(project, e.getMessage());
                }
            }
        }.queue();
    }
}
