package dev.bricked.idea;

import com.intellij.openapi.Disposable;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.util.Disposer;
import com.intellij.openapi.wm.StatusBar;
import com.intellij.openapi.wm.StatusBarWidget;
import com.intellij.openapi.wm.StatusBarWidgetFactory;
import com.intellij.openapi.wm.ToolWindow;
import com.intellij.openapi.wm.ToolWindowManager;
import com.intellij.util.Consumer;
import org.jetbrains.annotations.NotNull;

import java.awt.Component;
import java.awt.event.MouseEvent;
import java.nio.file.Files;
import java.nio.file.Path;

/** The brick in the status bar, only in projects with ev3.json */
public final class Ev3Widget implements StatusBarWidgetFactory {
    @Override
    public @NotNull String getId() {
        return "EV3";
    }

    @Override
    public @NotNull String getDisplayName() {
        return "EV3";
    }

    @Override
    public boolean isAvailable(@NotNull Project project) {
        return project.getBasePath() != null && Files.exists(Path.of(project.getBasePath(), "ev3.json"));
    }

    @Override
    public @NotNull StatusBarWidget createWidget(@NotNull Project project) {
        return new Widget(project);
    }

    private static final class Widget implements StatusBarWidget, StatusBarWidget.TextPresentation {
        private final Project project;
        private final Disposable life = Disposer.newDisposable("EV3 widget");

        Widget(Project project) {
            this.project = project;
        }

        @Override
        public @NotNull String ID() {
            return "EV3";
        }

        @Override
        public WidgetPresentation getPresentation() {
            return this;
        }

        @Override
        public void install(@NotNull StatusBar bar) {
            com.intellij.openapi.application.ApplicationManager.getApplication().invokeLater(
                () -> Bricks.listen(life, () -> {
                    bar.updateWidget(ID());
                    Updates.look(project, Bricks.current());
                }), o -> project.isDisposed());
        }

        @Override
        public void dispose() {
            Disposer.dispose(life);
        }

        @Override
        public @NotNull String getText() {
            return Bricks.current() == null ? "EV3: not connected" : Bricks.describe(Bricks.current());
        }

        @Override
        public float getAlignment() {
            return Component.CENTER_ALIGNMENT;
        }

        @Override
        public String getTooltipText() {
            return "EV3 brick";
        }

        @Override
        public Consumer<MouseEvent> getClickConsumer() {
            return e -> {
                final ToolWindow window = ToolWindowManager.getInstance(project).getToolWindow("EV3");
                if (window != null) window.show();
            };
        }
    }
}
