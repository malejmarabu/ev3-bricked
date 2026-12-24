package dev.bricked.idea;

import com.intellij.ide.util.PropertiesComponent;
import com.intellij.openapi.options.Configurable;
import com.intellij.ui.components.JBTextField;
import com.intellij.util.ui.FormBuilder;

import javax.swing.JComponent;
import javax.swing.JPanel;

public final class Ev3Settings implements Configurable {
    private static final String SOURCE = "ev3.updates";
    private final JBTextField python = new JBTextField(), updates = new JBTextField();

    @Override
    public String getDisplayName() {
        return "EV3";
    }

    @Override
    public JComponent createComponent() {
        python.getEmptyText().setText("found automatically");
        updates.getEmptyText().setText("owner/name, empty: the releases of Bricked OS");
        return FormBuilder.createFormBuilder().addLabeledComponent("Python 3.9 or newer:", python)
            .addLabeledComponent("Updates of the brick from GitHub:", updates)
            .addComponentFillVertically(new JPanel(), 0).getPanel();
    }

    @Override
    public boolean isModified() {
        return !python.getText().strip().equals(PropertiesComponent.getInstance().getValue(Tool.PYTHON, ""))
            || !updates.getText().strip().equals(PropertiesComponent.getInstance().getValue(SOURCE, ""));
    }

    @Override
    public void apply() {
        PropertiesComponent.getInstance().setValue(Tool.PYTHON, python.getText().strip(), "");
        Tool.forgetPython();
        final String source = updates.getText().strip();
        if (!source.equals(PropertiesComponent.getInstance().getValue(SOURCE, ""))) {
            PropertiesComponent.getInstance().setValue(SOURCE, source, "");
            Tool.later(null, null, "update", "--source", source);
        }
    }

    @Override
    public void reset() {
        python.setText(PropertiesComponent.getInstance().getValue(Tool.PYTHON, ""));
        updates.setText(PropertiesComponent.getInstance().getValue(SOURCE, ""));
    }
}
