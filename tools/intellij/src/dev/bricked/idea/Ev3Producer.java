package dev.bricked.idea;

import com.intellij.execution.actions.ConfigurationContext;
import com.intellij.execution.actions.ConfigurationFromContext;
import com.intellij.execution.actions.LazyRunConfigurationProducer;
import com.intellij.execution.configurations.ConfigurationFactory;
import com.intellij.execution.configurations.ConfigurationTypeUtil;
import com.intellij.openapi.project.DumbAware;
import com.intellij.openapi.util.Ref;
import com.intellij.openapi.vfs.VirtualFile;
import com.intellij.psi.PsiElement;
import org.jetbrains.annotations.NotNull;

import java.nio.file.Path;
import java.util.Set;

/** "Run ... on EV3" for a source file. In a project with ev3.json it is the first choice. */
public final class Ev3Producer extends LazyRunConfigurationProducer<Ev3Configuration> implements DumbAware {
    static final Set<String> KINDS = Set.of("java", "py", "cpp", "cc", "cxx", "c", "jar", "sh");

    @Override
    public @NotNull ConfigurationFactory getConfigurationFactory() {
        return ConfigurationTypeUtil.findConfigurationType(Ev3ConfigurationType.class).getConfigurationFactories()[0];
    }

    static String programOf(VirtualFile file) {
        if (file == null || !file.isInLocalFileSystem()) return null;
        if (file.getName().equals("ev3.json")) return file.getParent().getPath();
        if (file.isDirectory()) return file.findChild("ev3.json") != null ? file.getPath() : null;
        return file.getExtension() != null && KINDS.contains(file.getExtension()) ? file.getPath() : null;
    }

    private static boolean isProject(VirtualFile file) {
        for (VirtualFile f = file; f != null; f = f.getParent()) if (f.isDirectory() && f.findChild("ev3.json") != null) return true;
        return false;
    }

    private static VirtualFile fileOf(ConfigurationContext context) {
        return context.getLocation() == null ? null : context.getLocation().getVirtualFile();
    }

    @Override
    protected boolean setupConfigurationFromContext(@NotNull Ev3Configuration c, @NotNull ConfigurationContext context, @NotNull Ref<PsiElement> source) {
        final String program = programOf(fileOf(context));
        if (program == null || !isProject(fileOf(context)) && !program.equals(fileOf(context).getPath())) return false;
        c.program = program;
        c.setGeneratedName();
        return true;
    }

    @Override
    public boolean isConfigurationFromContext(@NotNull Ev3Configuration c, @NotNull ConfigurationContext context) {
        final String program = programOf(fileOf(context));
        return program != null && !c.program.isBlank() && Path.of(program).equals(Path.of(c.program));
    }

    @Override
    public boolean isPreferredConfiguration(ConfigurationFromContext self, ConfigurationFromContext other) {
        return isProject(self.getSourceElement().getContainingFile() == null ? null : self.getSourceElement().getContainingFile().getVirtualFile());
    }

    @Override
    public boolean shouldReplace(@NotNull ConfigurationFromContext self, @NotNull ConfigurationFromContext other) {
        // dev.bricked does not work on this computer
        return isPreferredConfiguration(self, other);
    }
}
