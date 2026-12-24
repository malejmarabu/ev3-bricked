package dev.bricked.idea;

import com.google.gson.JsonObject;
import com.intellij.execution.ExecutionException;
import com.intellij.execution.configurations.GeneralCommandLine;
import com.intellij.ide.impl.ProjectUtil;
import com.intellij.notification.NotificationGroupManager;
import com.intellij.notification.NotificationType;
import com.intellij.openapi.actionSystem.ActionUpdateThread;
import com.intellij.openapi.actionSystem.AnActionEvent;
import com.intellij.openapi.actionSystem.CommonDataKeys;
import com.intellij.openapi.application.ApplicationManager;
import com.intellij.openapi.fileChooser.FileChooser;
import com.intellij.openapi.fileChooser.FileChooserDescriptor;
import com.intellij.openapi.fileChooser.FileChooserDescriptorFactory;
import com.intellij.openapi.fileChooser.FileChooserFactory;
import com.intellij.openapi.fileChooser.FileSaverDescriptor;
import com.intellij.openapi.fileEditor.FileDocumentManager;
import com.intellij.openapi.fileEditor.FileEditorManager;
import com.intellij.openapi.progress.ProgressIndicator;
import com.intellij.openapi.progress.Task;
import com.intellij.openapi.project.DumbAwareAction;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.ui.ComboBox;
import com.intellij.openapi.ui.DialogWrapper;
import com.intellij.openapi.ui.Messages;
import com.intellij.openapi.ui.TextFieldWithBrowseButton;
import com.intellij.openapi.ui.ValidationInfo;
import com.intellij.openapi.ui.popup.JBPopupFactory;
import com.intellij.openapi.util.SystemInfo;
import com.intellij.openapi.vfs.LocalFileSystem;
import com.intellij.openapi.vfs.VirtualFile;
import com.intellij.openapi.vfs.VirtualFileWrapper;
import com.intellij.testFramework.LightVirtualFile;
import com.intellij.ui.components.JBTextField;
import com.intellij.util.ui.FormBuilder;
import org.jetbrains.annotations.NotNull;

import javax.swing.JComponent;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

final class Actions {
    private Actions() {}

    private abstract static class Base extends DumbAwareAction {
        @Override
        public @NotNull ActionUpdateThread getActionUpdateThread() {
            return ActionUpdateThread.BGT;
        }
    }

    public static final class Stop extends Base {
        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            Tool.later(e.getProject(), null, "stop");
        }
    }

    public static final class Push extends Base {
        @Override
        public void update(@NotNull AnActionEvent e) {
            e.getPresentation().setEnabledAndVisible(Ev3Producer.programOf(e.getData(CommonDataKeys.VIRTUAL_FILE)) != null);
        }

        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            FileDocumentManager.getInstance().saveAllDocuments();
            Tool.later(e.getProject(), out -> Ev3Window.refresh(e.getProject()), "push", Ev3Producer.programOf(e.getData(CommonDataKeys.VIRTUAL_FILE)));
        }
    }

    public static final class Screen extends Base {
        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            final Project project = e.getProject();
            final VirtualFileWrapper file = FileChooserFactory.getInstance()
                .createSaveFileDialog(new FileSaverDescriptor("Picture of the Display", "", "png"), project).save("ev3.png");
            if (file == null) return;
            Tool.later(project, out -> {
                final VirtualFile saved = LocalFileSystem.getInstance().refreshAndFindFileByNioFile(file.getFile().toPath());
                if (saved != null && project != null) FileEditorManager.getInstance(project).openFile(saved, true);
            }, "screen", file.getFile().getPath());
        }
    }

    public static final class Logs extends Base {
        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            final Project project = e.getProject();
            if (project == null) return;
            Tool.later(project, out -> FileEditorManager.getInstance(project).openFile(new LightVirtualFile("EV3 system log.txt", out.replace("\r", "")), true), "logs");
        }
    }

    public static final class Choose extends Base {
        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            final List<JsonObject> all = Bricks.all();
            final List<String> names = new ArrayList<>(all.stream().map(Bricks::describe).toList());
            names.add("Any brick that is connected");
            JBPopupFactory.getInstance().createPopupChooserBuilder(names).setTitle("Which Brick Do You Want to Use?").setItemChosenCallback(name -> {
                final int i = names.indexOf(name);
                Tool.later(e.getProject(), null, "use", i < all.size() ? all.get(i).get("serial").getAsString() : "auto");
            }).createPopup().showInBestPositionFor(e.getDataContext());
        }
    }

    /** Works with the brick that is used now. */
    private abstract static class OnBrick extends Base {
        abstract void act(Project project, String name, String serial);

        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            final JsonObject brick = Bricks.current();
            if (brick == null) Tool.error(e.getProject(), "No brick is connected. The tool window EV3 shows how to connect it.");
            else act(e.getProject(), brick.get("name").getAsString(), brick.get("serial").getAsString());
        }

        static void power(Project project, String text, String name, String... arguments) {
            if (Messages.showOkCancelDialog(project, text + " " + name + "? A running program is stopped.", "EV3", text, Messages.getCancelButton(), null) == Messages.OK)
                Tool.later(project, null, arguments);
        }
    }

    public static final class Reboot extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            power(project, "Restart", name, "reboot", "--brick", serial);
        }
    }

    public static final class Off extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            power(project, "Switch Off", name, "off", "--brick", serial);
        }
    }

    public static final class Rename extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            final String to = Messages.showInputDialog(project, "Name of the brick (letters, digits and dashes):", "EV3", null, name, null);
            if (to != null && !to.isBlank()) Tool.later(project, null, "rename", "--brick", serial, to.strip());
        }
    }

    public static final class Ssh extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            try {
                final GeneralCommandLine line = Tool.command("ssh", "--brick", serial);
                if (!SystemInfo.isWindows) {
                    Messages.showInputDialog(project, "Run this in a terminal:", "EV3 SSH", null, line.getCommandLineString(), null);
                    return;
                }
                final List<String> words = new ArrayList<>(List.of("cmd", "/c", "start", "EV3 SSH", "cmd", "/k"));
                words.add(line.getExePath());
                words.addAll(line.getParametersList().getList());
                new GeneralCommandLine(words).createProcess();
            } catch (ExecutionException x) {
                Tool.error(project, x.getMessage());
            }
        }
    }

    public static final class Update extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            final int i = Messages.showDialog(project, "Where is the update for " + name + "?", "EV3", new String[] {"GitHub", "File…", Messages.getCancelButton()}, 0, null);
            if (i == 0) Updates.check(project, Bricks.current(), false);
            if (i != 1) return;
            final VirtualFile file = FileChooser.chooseFile(new FileChooserDescriptor(true, false, false, false, false, false)
                .withTitle("Update of the Brick").withFileFilter(f -> "ev3update".equals(f.getExtension())), project, null);
            if (file != null) Updates.install(project, name, file.getNameWithoutExtension(), "--brick", serial, file.getPath());
        }
    }

    public static final class Java extends OnBrick {
        @Override
        void act(Project project, String name, String serial) {
            final int i = Messages.showDialog(project, "OpenJDK 8 from Azul (free, license GPL-2.0 with the Classpath exception)\nis downloaded, 115 MB, and copied to the brick. "
                + "It takes several minutes,\ndo not turn the brick off.", "Install Java on " + name,
                new String[] {"Install", "I Have a File…", Messages.getCancelButton()}, 0, null);
            if (i != 0 && i != 1) return;
            final VirtualFile file = i == 0 ? null : FileChooser.chooseFile(new FileChooserDescriptor(true, false, false, true, false, false).withTitle("Archive with Java for the Brick"), project, null);
            if (i == 1 && file == null) return;
            new Task.Backgroundable(project, "Installing Java on " + name + ", do not turn it off", false) {
                @Override
                public void run(@NotNull ProgressIndicator indicator) {
                    try {
                        final List<String> line = new ArrayList<>(List.of("java", "--json", "--brick", serial));
                        if (file != null) line.add(file.getPath());
                        final JsonObject last = Tool.steps(indicator, "The brick prepares Java, it takes several minutes", line.toArray(String[]::new));
                        final String version = (last.get("already").getAsBoolean() ? name + " has Java already: " : "Java is installed on " + name + ": ") + last.get("version").getAsString();
                        NotificationGroupManager.getInstance().getNotificationGroup("EV3").createNotification("EV3", version, NotificationType.INFORMATION).notify(project);
                    } catch (ExecutionException e) {
                        Tool.error(project, e.getMessage());
                    }
                }
            }.queue();
        }
    }

    public static final class New extends Base {
        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            final Dialog dialog = new Dialog(e.getProject());
            if (!dialog.showAndGet()) return;
            final Path folder = dialog.folder();
            Tool.later(e.getProject(), out -> ProjectUtil.openOrImport(folder, e.getProject(), true), "new",
                new String[] {"java", "python", "micropython", "cpp"}[dialog.language.getSelectedIndex()], folder.toString());
        }

        private static final class Dialog extends DialogWrapper {
            final ComboBox<String> language = new ComboBox<>(new String[] {"Java", "Python", "MicroPython", "C++"});
            final JBTextField name = new JBTextField("robot");
            final TextFieldWithBrowseButton parent = new TextFieldWithBrowseButton();

            Dialog(Project project) {
                super(project);
                setTitle("New EV3 Project");
                parent.setText(ProjectUtil.getBaseDir());
                parent.addBrowseFolderListener(project, FileChooserDescriptorFactory.createSingleFolderDescriptor().withTitle("Location"));
                init();
            }

            Path folder() {
                return Path.of(parent.getText().strip(), name.getText().strip());
            }

            @Override
            protected ValidationInfo doValidate() {
                if (!name.getText().strip().matches("[\\p{L}\\d_-][\\p{L}\\d_ .-]*")) return new ValidationInfo("Use letters, digits, spaces and dashes", name);
                if (Files.exists(folder())) return new ValidationInfo("The folder exists already", name);
                return null;
            }

            @Override
            protected JComponent createCenterPanel() {
                return FormBuilder.createFormBuilder().addLabeledComponent("Language:", language).addLabeledComponent("Name:", name)
                    .addLabeledComponent("Location:", parent).getPanel();
            }
        }
    }
}
