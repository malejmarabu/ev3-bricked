package dev.bricked.idea;

import com.intellij.execution.ExecutionException;
import com.intellij.execution.Executor;
import com.intellij.execution.configurations.CommandLineState;
import com.intellij.execution.configurations.ConfigurationFactory;
import com.intellij.execution.configurations.LocatableConfigurationBase;
import com.intellij.execution.configurations.RunConfiguration;
import com.intellij.execution.configurations.RunConfigurationOptions;
import com.intellij.execution.configurations.RunProfileState;
import com.intellij.execution.configurations.RuntimeConfigurationError;
import com.intellij.execution.filters.RegexpFilter;
import com.intellij.execution.process.ProcessHandler;
import com.intellij.execution.runners.ExecutionEnvironment;
import com.intellij.openapi.fileChooser.FileChooserDescriptor;
import com.intellij.openapi.options.SettingsEditor;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.ui.TextFieldWithBrowseButton;
import com.intellij.openapi.util.JDOMExternalizerUtil;
import com.intellij.util.execution.ParametersListUtil;
import com.intellij.ui.components.JBTextField;
import com.intellij.util.ui.FormBuilder;
import org.jdom.Element;
import org.jetbrains.annotations.NotNull;

import javax.swing.JComponent;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

public final class Ev3Configuration extends LocatableConfigurationBase<RunConfigurationOptions> {
    String program = "", arguments = "", brick = "";

    Ev3Configuration(Project project, ConfigurationFactory factory, String name) {
        super(project, factory, name);
    }

    @Override
    public void readExternal(@NotNull Element element) {
        super.readExternal(element);
        program = read(element, "program");
        arguments = read(element, "arguments");
        brick = read(element, "brick");
    }

    private static String read(Element element, String name) {
        final String value = JDOMExternalizerUtil.readField(element, name);
        return value == null ? "" : value;
    }

    @Override
    public void writeExternal(@NotNull Element element) {
        super.writeExternal(element);
        JDOMExternalizerUtil.writeField(element, "program", program);
        JDOMExternalizerUtil.writeField(element, "arguments", arguments);
        JDOMExternalizerUtil.writeField(element, "brick", brick);
    }

    @Override
    public void checkConfiguration() throws RuntimeConfigurationError {
        if (program.isBlank() || !Files.exists(Path.of(program))) throw new RuntimeConfigurationError("The program does not exist");
    }

    @Override
    public String suggestedName() {
        return program.isBlank() ? null : Path.of(program).getFileName() + " on EV3";
    }

    @Override
    public @NotNull SettingsEditor<? extends RunConfiguration> getConfigurationEditor() {
        return new Editor(getProject());
    }

    @Override
    public RunProfileState getState(@NotNull Executor executor, @NotNull ExecutionEnvironment environment) {
        final CommandLineState state = new CommandLineState(environment) {
            @Override
            protected @NotNull ProcessHandler startProcess() throws ExecutionException {
                final List<String> words = new ArrayList<>();
                if (!brick.isBlank()) words.addAll(List.of("--brick", brick));
                words.add(program);
                words.addAll(ParametersListUtil.parse(arguments));
                return Ev3Console.start(getProject(), program, "run", words);
            }
        };
        // errors of the compilers are links
        state.addConsoleFilters(new RegexpFilter(getProject(), RegexpFilter.FILE_PATH_MACROS + ":" + RegexpFilter.LINE_MACROS + ".*"));
        return state;
    }

    private static final class Editor extends SettingsEditor<Ev3Configuration> {
        private final TextFieldWithBrowseButton program = new TextFieldWithBrowseButton();
        private final JBTextField arguments = new JBTextField(), brick = new JBTextField();

        Editor(Project project) {
            program.addBrowseFolderListener(project, new FileChooserDescriptor(true, true, true, true, false, false)
                .withTitle("A Program or a Folder with ev3.json"));
            brick.getEmptyText().setText("any brick that is connected");
        }

        @Override
        protected void resetEditorFrom(@NotNull Ev3Configuration c) {
            program.setText(c.program);
            arguments.setText(c.arguments);
            brick.setText(c.brick);
        }

        @Override
        protected void applyEditorTo(@NotNull Ev3Configuration c) {
            c.program = program.getText().strip();
            c.arguments = arguments.getText();
            c.brick = brick.getText().strip();
        }

        @Override
        protected @NotNull JComponent createEditor() {
            return FormBuilder.createFormBuilder()
                .addLabeledComponent("Program or project:", program)
                .addLabeledComponent("Arguments:", arguments)
                .addLabeledComponent("Brick:", brick)
                .getPanel();
        }
    }
}
