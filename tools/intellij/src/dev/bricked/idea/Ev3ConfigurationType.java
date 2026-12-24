package dev.bricked.idea;

import com.intellij.execution.configurations.ConfigurationFactory;
import com.intellij.execution.configurations.ConfigurationTypeBase;
import com.intellij.execution.configurations.RunConfiguration;
import com.intellij.openapi.project.DumbAware;
import com.intellij.openapi.project.Project;
import org.jetbrains.annotations.NotNull;

public final class Ev3ConfigurationType extends ConfigurationTypeBase implements DumbAware {
    public Ev3ConfigurationType() {
        super("Ev3Run", "EV3", "Runs a program on the EV3 brick", Icons.EV3);
        addFactory(new ConfigurationFactory(this) {
            @Override
            public @NotNull String getId() {
                return "Ev3Run";
            }

            @Override
            public boolean isEditableInDumbMode() {
                return true;
            }

            @Override
            public @NotNull RunConfiguration createTemplateConfiguration(@NotNull Project project) {
                final Ev3Configuration c = new Ev3Configuration(project, this, "EV3");
                c.program = project.getBasePath() == null ? "" : project.getBasePath();
                return c;
            }
        });
    }
}
