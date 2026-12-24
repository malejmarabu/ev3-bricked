package dev.bricked.idea;

import com.google.gson.JsonArray;
import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import com.intellij.icons.AllIcons;
import com.intellij.ide.util.PropertiesComponent;
import com.intellij.openapi.Disposable;
import com.intellij.openapi.actionSystem.ActionManager;
import com.intellij.openapi.actionSystem.ActionToolbar;
import com.intellij.openapi.actionSystem.ActionUpdateThread;
import com.intellij.openapi.actionSystem.AnActionEvent;
import com.intellij.openapi.actionSystem.CustomShortcutSet;
import com.intellij.openapi.actionSystem.DefaultActionGroup;
import com.intellij.openapi.actionSystem.ToggleAction;
import com.intellij.openapi.application.ApplicationManager;
import com.intellij.openapi.fileChooser.FileChooser;
import com.intellij.openapi.fileChooser.FileChooserDescriptorFactory;
import com.intellij.openapi.fileChooser.FileChooserFactory;
import com.intellij.openapi.fileChooser.FileSaverDescriptor;
import com.intellij.openapi.project.DumbAware;
import com.intellij.openapi.project.DumbAwareAction;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.project.ProjectManager;
import com.intellij.openapi.ui.Messages;
import com.intellij.openapi.ui.SimpleToolWindowPanel;
import com.intellij.openapi.vfs.VirtualFileWrapper;
import com.intellij.openapi.wm.ToolWindow;
import com.intellij.openapi.wm.ToolWindowFactory;
import com.intellij.ui.ColoredTreeCellRenderer;
import com.intellij.ui.OnePixelSplitter;
import com.intellij.ui.PopupHandler;
import com.intellij.ui.SimpleTextAttributes;
import com.intellij.ui.components.JBLabel;
import com.intellij.ui.components.JBPanel;
import com.intellij.ui.components.JBScrollPane;
import com.intellij.ui.content.ContentFactory;
import com.intellij.ui.table.JBTable;
import com.intellij.ui.treeStructure.Tree;
import com.intellij.util.ui.JBUI;
import org.jetbrains.annotations.NotNull;

import javax.swing.Icon;
import javax.swing.JPanel;
import javax.swing.JTree;
import javax.swing.event.TreeExpansionEvent;
import javax.swing.event.TreeWillExpandListener;
import javax.swing.table.DefaultTableModel;
import javax.swing.tree.DefaultMutableTreeNode;
import javax.swing.tree.DefaultTreeModel;
import javax.swing.tree.TreePath;
import java.awt.BorderLayout;
import java.awt.event.HierarchyEvent;
import java.awt.event.MouseAdapter;
import java.awt.event.MouseEvent;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;

/** Display, buttons, motors, sensors and files of the brick */
public final class Ev3Window implements ToolWindowFactory, DumbAware {
    private static final com.intellij.openapi.util.Key<View> VIEW = com.intellij.openapi.util.Key.create("ev3.view");

    @Override
    public void createToolWindowContent(@NotNull Project project, @NotNull ToolWindow window) {
        final View view = new View(project, window.getDisposable());
        project.putUserData(VIEW, view);
        window.getContentManager().addContent(ContentFactory.getInstance().createContent(view, "", false));
    }

    static void refresh(Project project) {
        final View view = project == null ? null : project.getUserData(VIEW);
        if (view != null) view.load(view.root);
    }

    static void refreshLater(Project project) {
        ApplicationManager.getApplication().invokeLater(() -> {
            if (!project.isDisposed()) refresh(project);
        });
    }

    /** Parts of the window that can be hidden, the same in all projects */
    private enum Part {
        DISPLAY("Display"), BUTTONS("Buttons"), PORTS("Motors and Sensors"), FILES("Programs on the Brick");

        final String text;

        Part(String text) {
            this.text = text;
        }

        boolean shown() {
            return PropertiesComponent.getInstance().getBoolean("ev3.show." + name().toLowerCase(java.util.Locale.ROOT), true);
        }

        void show(boolean on) {
            PropertiesComponent.getInstance().setValue("ev3.show." + name().toLowerCase(java.util.Locale.ROOT), on, true);
            for (Project p : ProjectManager.getInstance().getOpenProjects()) {
                final View view = p.getUserData(VIEW);
                if (view != null) view.arrange();
            }
        }
    }

    private static final class Show extends ToggleAction implements DumbAware {
        private final Part part;

        Show(Part part) {
            super(part.text);
            this.part = part;
        }

        @Override
        public @NotNull ActionUpdateThread getActionUpdateThread() {
            return ActionUpdateThread.BGT;
        }

        @Override
        public boolean isSelected(@NotNull AnActionEvent e) {
            return part.shown();
        }

        @Override
        public void setSelected(@NotNull AnActionEvent e, boolean on) {
            part.show(on);
        }
    }

    private record Entry(String path, String name, boolean folder, boolean program, long size) {}

    static final class View extends SimpleToolWindowPanel {
        private final Project project;
        private final JBLabel status = new JBLabel("Looking for a brick…");
        private final BrickView view;
        private final DefaultTableModel ports = new DefaultTableModel(new Object[] {"Port", "Device", "Value"}, 0) {
            @Override
            public boolean isCellEditable(int row, int column) {
                return false;
            }
        };
        final DefaultMutableTreeNode root = new DefaultMutableTreeNode(new Entry("", "Programs on the brick", true, false, 0));
        private final DefaultTreeModel files = new DefaultTreeModel(root, true);
        private final Tree tree = new Tree(files);
        private final List<Tool.Follow> follows = new ArrayList<>();
        private String shown = "", running = "";
        private final JBScrollPane devices, programs;
        private final OnePixelSplitter splitter = new OnePixelSplitter(true, 0.7f);

        View(Project project, Disposable parent) {
            super(true, true);
            this.project = project;

            view = new BrickView((key, time) -> {
                if (Bricks.current() != null) Tool.quietly(null, "key", "--wait", "1", key, String.valueOf(time));
            });
            final JPanel top = new JBPanel<>(new BorderLayout(0, JBUI.scale(8)));
            top.setBorder(JBUI.Borders.empty(8));
            top.add(status, BorderLayout.NORTH);
            top.add(view, BorderLayout.CENTER);

            final JBTable table = new JBTable(ports);
            table.setVisibleRowCount(6);
            table.getEmptyText().setText("No motors or sensors");
            table.getColumnModel().getColumn(0).setMaxWidth(JBUI.scale(50));

            tree.setCellRenderer(new ColoredTreeCellRenderer() {
                @Override
                public void customizeCellRenderer(@NotNull JTree t, Object value, boolean selected, boolean expanded, boolean leaf, int row, boolean focus) {
                    if (!(((DefaultMutableTreeNode) value).getUserObject() instanceof Entry e)) return;
                    final Icon icon = e.folder ? AllIcons.Nodes.Folder : e.program ? AllIcons.Actions.Execute : AllIcons.FileTypes.Any_type;
                    setIcon(icon);
                    append(e.name);
                    if (!e.folder) append("  " + (e.size < 1024 ? e.size + " B" : e.size / 1024 + " kB"), SimpleTextAttributes.GRAYED_ATTRIBUTES);
                }
            });
            tree.addTreeWillExpandListener(new TreeWillExpandListener() {
                @Override
                public void treeWillExpand(TreeExpansionEvent event) {
                    final DefaultMutableTreeNode node = (DefaultMutableTreeNode) event.getPath().getLastPathComponent();
                    if (node != root && node.getChildCount() == 0) load(node);
                }

                @Override
                public void treeWillCollapse(TreeExpansionEvent event) {}
            });
            tree.addMouseListener(new MouseAdapter() {
                @Override
                public void mouseClicked(MouseEvent e) {
                    if (e.getClickCount() == 2 && selected() != null && selected().program) start();
                }
            });

            final JPanel tables = new JPanel(new BorderLayout());
            tables.add(top, BorderLayout.NORTH);
            devices = new JBScrollPane(table);
            tables.add(devices, BorderLayout.CENTER);
            splitter.setFirstComponent(new JBScrollPane(tables));
            programs = new JBScrollPane(tree);
            setContent(splitter);
            arrange();
            final ActionToolbar toolbar = ActionManager.getInstance().createActionToolbar("EV3", actions(), true);
            toolbar.setTargetComponent(this);
            setToolbar(toolbar.getComponent());

            Bricks.listen(parent, this::update);
            // The brick is asked only while somebody can see it.
            addHierarchyListener(e -> {
                if ((e.getChangeFlags() & HierarchyEvent.SHOWING_CHANGED) != 0) update();
            });
            com.intellij.openapi.util.Disposer.register(parent, this::stop);
            update();
        }

        /** Shows only the parts that the user wants. */
        private void arrange() {
            view.parts(Part.DISPLAY.shown(), Part.BUTTONS.shown(), Part.PORTS.shown());
            devices.setVisible(Part.PORTS.shown());
            splitter.setSecondComponent(Part.FILES.shown() ? programs : null);
            revalidate();
            repaint();
            if (!shown.isEmpty()) update();
        }

        private void stop() {
            follows.forEach(Tool.Follow::stop);
            follows.clear();
        }

        private void update() {
            final JsonObject brick = Bricks.current();
            Updates.look(project, brick);
            status.setText(brick != null ? Bricks.describe(brick)
                : "<html>No brick is connected.<br>Connect the USB cable, or pair the brick once over Bluetooth.</html>");
            final String serial = brick != null && isShowing() ? brick.get("serial").getAsString() : "";
            // A picture that nobody sees would only slow Bluetooth down.
            final String now = serial.isEmpty() ? "" : serial + Part.DISPLAY.shown();
            if (now.equals(shown)) return;
            shown = now;
            stop();
            running = "";
            if (serial.isEmpty()) {
                if (brick == null) {
                    view.disconnected();
                    ports.setRowCount(0);
                    root.removeAllChildren();
                    files.reload();
                }
                return;
            }
            view.connected(brick.get("name").getAsString());
            if (Part.DISPLAY.shown()) follows.add(new Tool.Follow(s -> {
                if (s.has("data")) view.show(HexFormat.of().parseHex(s.get("data").getAsString())); // not when it has no display
            }, "screen", "--json", "--follow", "300"));
            follows.add(new Tool.Follow(this::live, "watch", "--json", "--interval", "300"));
            load(root);
        }

        private void live(JsonObject s) {
            final JsonObject brick = Bricks.current();
            if (brick == null) return; // it was switched off just now
            brick.add("battery", s.getAsJsonObject("battery").get("percent"));
            final String program = running = s.get("program").getAsString();
            status.setText(Bricks.describe(brick) + (program.isEmpty() ? "" : ", runs " + program));
            final List<Object[]> rows = new ArrayList<>();
            final Map<String, String> devices = new HashMap<>();
            for (JsonElement e : s.getAsJsonArray("motors")) {
                final JsonObject m = e.getAsJsonObject();
                if (m.has("name")) rows.add(new Object[] {m.get("port").getAsString(), m.get("name").getAsString(),
                    m.get("position").getAsInt() + "°   " + m.get("speed").getAsInt() + "°/s"});
            }
            for (JsonElement e : s.getAsJsonArray("sensors")) {
                final JsonObject m = e.getAsJsonObject();
                if (!m.has("name")) continue;
                final StringBuilder values = new StringBuilder();
                for (JsonElement v : m.getAsJsonArray("values")) values.append(v.getAsInt()).append(' ');
                rows.add(new Object[] {m.get("port").getAsString(), m.get("name").getAsString() + " " + m.get("mode").getAsString(), values + m.get("units").getAsString()});
            }
            for (Object[] row : rows) devices.put((String) row[0], (String) row[1]);
            view.state(!program.isEmpty(), devices);
            if (ports.getRowCount() != rows.size()) ports.setRowCount(rows.size());
            for (int r = 0; r < rows.size(); ++r)
                for (int c = 0; c < 3; ++c) if (!rows.get(r)[c].equals(ports.getValueAt(r, c))) ports.setValueAt(rows.get(r)[c], r, c);
        }

        void load(DefaultMutableTreeNode node) {
            if (Bricks.current() == null) return;
            final String folder = ((Entry) node.getUserObject()).path;
            Tool.quietly(out -> {
                if (Bricks.current() == null) return;
                node.removeAllChildren();
                final JsonArray list = JsonParser.parseString(out).getAsJsonArray();
                for (JsonElement e : list) {
                    final JsonObject f = e.getAsJsonObject();
                    final String name = f.get("name").getAsString();
                    final boolean isFolder = f.get("folder").getAsBoolean();
                    final boolean program = !isFolder && (f.get("program").getAsBoolean() || name.matches(".*\\.(jar|py|sh)"));
                    node.add(new DefaultMutableTreeNode(new Entry(folder.isEmpty() ? name : folder + "/" + name, name, isFolder, program, f.get("size").getAsLong()), isFolder));
                }
                files.reload(node);
                tree.expandPath(new TreePath(node.getPath()));
            }, "ls", "--wait", "3", "--json", folder);
        }

        private Entry selected() {
            final TreePath path = tree.getSelectionPath();
            return path != null && ((DefaultMutableTreeNode) path.getLastPathComponent()).getUserObject() instanceof Entry e && !e.path.isEmpty() ? e : null;
        }

        private void start() {
            final Entry e = selected();
            Ev3Console.open(project, e.name + " on EV3", "start", e.path);
        }

        private void download() {
            final Entry e = selected();
            if (e.folder) {
                final var to = FileChooser.chooseFile(FileChooserDescriptorFactory.createSingleFolderDescriptor().withTitle("Download " + e.name + " Here"), project, null);
                if (to != null) Tool.later(project, out -> to.refresh(true, true), "get", e.path, java.nio.file.Path.of(to.getPath(), e.name).toString());
                return;
            }
            final VirtualFileWrapper to = FileChooserFactory.getInstance().createSaveFileDialog(new FileSaverDescriptor("Download from the Brick", ""), project).save(e.name);
            if (to != null) Tool.later(project, null, "get", e.path, to.getFile().getPath());
        }

        private void delete() {
            final Entry e = selected();
            final String text = "Delete " + e.path + " from the brick?" + (e.folder ? " It is deleted with everything that the program has written." : "");
            if (Messages.showOkCancelDialog(project, text, "EV3", "Delete", Messages.getCancelButton(), null) == Messages.OK)
                Tool.later(project, out -> load(root), "rm", e.path);
        }

        private DefaultActionGroup actions() {
            final DefaultActionGroup group = new DefaultActionGroup();
            group.add(new Item("Refresh", AllIcons.Actions.Refresh, () -> Bricks.current() != null, () -> load(root)));
            final Item start = new Item("Start on the Brick", AllIcons.Actions.Execute, () -> selected() != null && selected().program, this::start);
            final Item download = new Item("Download", AllIcons.Actions.Download, () -> selected() != null, this::download);
            final Item delete = new Item("Delete", AllIcons.Actions.GC, () -> selected() != null, this::delete);
            delete.registerCustomShortcutSet(CustomShortcutSet.fromString("DELETE"), tree);
            PopupHandler.installPopupMenu(tree, new DefaultActionGroup(start, download, delete), "EV3Files");
            group.add(start);
            group.add(new Item("Stop the Program", AllIcons.Actions.Suspend, () -> Bricks.current() != null, () -> Tool.later(project, null, "stop")));
            group.add(new Item("Show the Running Program", AllIcons.Debugger.Console, () -> !running.isEmpty(), () -> Ev3Console.open(project, running + " on EV3", "attach")));
            group.addSeparator();
            group.add(download);
            group.add(delete);
            group.addSeparator();
            final DefaultActionGroup parts = new DefaultActionGroup("Show and Hide", true);
            parts.getTemplatePresentation().setIcon(AllIcons.Actions.Show);
            for (Part part : Part.values()) parts.add(new Show(part));
            group.add(parts);
            final DefaultActionGroup more = new DefaultActionGroup("Brick", true);
            more.getTemplatePresentation().setIcon(AllIcons.General.Settings);
            for (String id : new String[] {"Choose", "Ssh", "Update", "Java", "Rename", "Reboot", "Off"}) more.add(ActionManager.getInstance().getAction("Ev3." + id));
            group.add(more);
            return group;
        }
    }

    private static final class Item extends DumbAwareAction {
        private final java.util.function.BooleanSupplier enabled;
        private final Runnable action;

        Item(String text, Icon icon, java.util.function.BooleanSupplier enabled, Runnable action) {
            super(text, null, icon);
            this.enabled = enabled;
            this.action = action;
        }

        @Override
        public @NotNull ActionUpdateThread getActionUpdateThread() {
            return ActionUpdateThread.EDT;
        }

        @Override
        public void update(@NotNull AnActionEvent e) {
            e.getPresentation().setEnabled(enabled.getAsBoolean());
        }

        @Override
        public void actionPerformed(@NotNull AnActionEvent e) {
            action.run();
        }
    }
}
