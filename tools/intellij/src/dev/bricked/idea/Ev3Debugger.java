package dev.bricked.idea;

import com.google.gson.JsonArray;
import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.intellij.execution.ExecutionException;
import com.intellij.execution.configurations.RunProfile;
import com.intellij.execution.configurations.RunProfileState;
import com.intellij.execution.configurations.RunnerSettings;
import com.intellij.execution.executors.DefaultDebugExecutor;
import com.intellij.execution.filters.RegexpFilter;
import com.intellij.execution.filters.TextConsoleBuilder;
import com.intellij.execution.filters.TextConsoleBuilderFactory;
import com.intellij.execution.process.ProcessHandler;
import com.intellij.execution.runners.ExecutionEnvironment;
import com.intellij.execution.runners.GenericProgramRunner;
import com.intellij.execution.ui.ConsoleView;
import com.intellij.execution.ui.ExecutionConsole;
import com.intellij.execution.ui.RunContentDescriptor;
import com.intellij.icons.AllIcons;
import com.intellij.openapi.editor.Document;
import com.intellij.openapi.editor.EditorFactory;
import com.intellij.openapi.fileEditor.FileDocumentManager;
import com.intellij.openapi.fileTypes.FileType;
import com.intellij.openapi.fileTypes.PlainTextFileType;
import com.intellij.openapi.project.Project;
import com.intellij.openapi.vfs.LocalFileSystem;
import com.intellij.openapi.vfs.VfsUtilCore;
import com.intellij.openapi.vfs.VirtualFile;
import com.intellij.ui.ColoredTextContainer;
import com.intellij.ui.SimpleTextAttributes;
import com.intellij.util.execution.ParametersListUtil;
import com.intellij.xdebugger.XDebugProcess;
import com.intellij.xdebugger.XDebugProcessStarter;
import com.intellij.xdebugger.XDebugSession;
import com.intellij.xdebugger.XDebuggerManager;
import com.intellij.xdebugger.XDebuggerUtil;
import com.intellij.xdebugger.XExpression;
import com.intellij.xdebugger.XSourcePosition;
import com.intellij.xdebugger.breakpoints.SuspendPolicy;
import com.intellij.xdebugger.breakpoints.XBreakpoint;
import com.intellij.xdebugger.breakpoints.XBreakpointHandler;
import com.intellij.xdebugger.breakpoints.XBreakpointProperties;
import com.intellij.xdebugger.breakpoints.XBreakpointType;
import com.intellij.xdebugger.breakpoints.XLineBreakpoint;
import com.intellij.xdebugger.breakpoints.XLineBreakpointType;
import com.intellij.xdebugger.evaluation.EvaluationMode;
import com.intellij.xdebugger.evaluation.XDebuggerEditorsProvider;
import com.intellij.xdebugger.evaluation.XDebuggerEvaluator;
import com.intellij.xdebugger.frame.XCompositeNode;
import com.intellij.xdebugger.frame.XExecutionStack;
import com.intellij.xdebugger.frame.XNamedValue;
import com.intellij.xdebugger.frame.XStackFrame;
import com.intellij.xdebugger.frame.XSuspendContext;
import com.intellij.xdebugger.frame.XValue;
import com.intellij.xdebugger.frame.XValueChildrenList;
import com.intellij.xdebugger.frame.XValueGroup;
import com.intellij.xdebugger.frame.XValueModifier;
import com.intellij.xdebugger.frame.XValueNode;
import com.intellij.xdebugger.frame.XValuePlace;
import org.jetbrains.annotations.NotNull;
import org.jetbrains.annotations.Nullable;

import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;

/** The green bug: breakpoints, steps and variables of a program that runs on the brick */
final class Ev3Debugger extends XDebugProcess {
    private static final Editors EDITORS = new Editors();
    private final Ev3Configuration configuration;
    private final Dap dap;
    private final Map<String, List<XLineBreakpoint<?>>> breakpoints = new HashMap<>();
    private final Map<Integer, XLineBreakpoint<?>> numbers = new HashMap<>();
    private final XBreakpointHandler<?>[] handlers;
    private boolean ready;
    private XSourcePosition target; // of "Run to Cursor"

    private Ev3Debugger(XDebugSession session, Ev3Configuration configuration) throws ExecutionException {
        super(session);
        this.configuration = configuration;
        dap = new Dap(this::event);
        // Java, Kotlin or Python of the IDE have their own kinds of breakpoints.
        final List<XBreakpointHandler<?>> all = new ArrayList<>();
        for (XBreakpointType<?, ?> type : XBreakpointType.EXTENSION_POINT_NAME.getExtensionList())
            if (type instanceof XLineBreakpointType<?> line) all.add(handler(line));
        handlers = all.toArray(XBreakpointHandler[]::new);
    }

    @SuppressWarnings({"unchecked", "rawtypes"})
    private XBreakpointHandler<?> handler(XLineBreakpointType<?> type) {
        return new XBreakpointHandler(type.getClass()) {
            @Override
            public void registerBreakpoint(@NotNull XBreakpoint b) {
                if (b instanceof XLineBreakpoint<?> line) change(line, true);
            }

            @Override
            public void unregisterBreakpoint(@NotNull XBreakpoint b, boolean temporary) {
                if (b instanceof XLineBreakpoint<?> line) change(line, false);
            }
        };
    }

    // ---------------------------------------------------------------- helpers for the protocol

    private static JsonObject object(Object... pairs) {
        final JsonObject o = new JsonObject();
        for (int i = 0; i < pairs.length; i += 2) {
            switch (pairs[i + 1]) {
                case Number n -> o.addProperty((String) pairs[i], n);
                case Boolean b -> o.addProperty((String) pairs[i], b);
                case JsonElement e -> o.add((String) pairs[i], e);
                case Object x -> o.addProperty((String) pairs[i], x.toString());
            }
        }
        return o;
    }

    private static String text(JsonObject o, String name) {
        return o.has(name) && !o.get(name).isJsonNull() ? o.get(name).getAsString() : "";
    }

    private static int integer(JsonObject o, String name) {
        return o.has(name) && !o.get(name).isJsonNull() ? o.get(name).getAsInt() : 0;
    }

    /** Python has the address of a thread as its number. */
    private static long thread(JsonObject o, String name) {
        return o.has(name) ? o.get(name).getAsLong() : 0;
    }

    private static String message(Throwable e) {
        return e instanceof CompletionException && e.getCause() != null ? e.getCause().getMessage() : String.valueOf(e.getMessage());
    }

    private static List<JsonObject> list(JsonObject o, String name) {
        return o.has(name) ? o.getAsJsonArray(name).asList().stream().map(JsonElement::getAsJsonObject).toList() : List.of();
    }

    // ---------------------------------------------------------------- start and end

    @Override
    public void sessionInitialized() {
        dap.listen();
        final JsonArray arguments = new JsonArray();
        ParametersListUtil.parse(configuration.arguments).forEach(arguments::add);
        final JsonObject launch = object("program", configuration.program, "args", arguments);
        if (!configuration.brick.isBlank()) launch.addProperty("brick", configuration.brick);
        dap.ask("initialize", object("adapterID", "ev3")).thenCompose(r -> dap.ask("launch", launch)).exceptionally(e -> {
            getSession().reportError(message(e));
            dap.destroyProcess();
            return null;
        });
    }

    @Override
    protected ProcessHandler doGetProcessHandler() {
        return dap;
    }

    @Override
    public @NotNull ExecutionConsole createConsole() {
        final TextConsoleBuilder builder = TextConsoleBuilderFactory.getInstance().createBuilder(getSession().getProject());
        builder.addFilter(new RegexpFilter(getSession().getProject(), RegexpFilter.FILE_PATH_MACROS + ":" + RegexpFilter.LINE_MACROS + ".*"));
        final ConsoleView console = builder.getConsole();
        console.attachToProcess(dap);
        return console;
    }

    @Override
    public void stop() {
        if (!dap.isProcessTerminated() && !dap.isProcessTerminating()) dap.destroyProcess();
    }

    @Override
    public @NotNull XDebuggerEditorsProvider getEditorsProvider() {
        return EDITORS;
    }

    private void event(JsonObject m) {
        final JsonObject body = m.has("body") ? m.getAsJsonObject("body") : new JsonObject();
        switch (m.get("event").getAsString()) {
            case "initialized" -> {
                final List<CompletableFuture<?>> sent = new ArrayList<>();
                synchronized (breakpoints) {
                    ready = true;
                    breakpoints.keySet().forEach(f -> sent.add(send(f)));
                }
                final JsonArray filters = new JsonArray();
                filters.add("uncaught");
                sent.add(dap.ask("setExceptionBreakpoints", object("filters", filters)));
                CompletableFuture.allOf(sent.toArray(CompletableFuture[]::new)).whenComplete((r, e) -> dap.ask("configurationDone", new JsonObject()));
            }
            case "breakpoint" -> {
                final JsonObject b = body.getAsJsonObject("breakpoint");
                final XLineBreakpoint<?> line;
                synchronized (breakpoints) {
                    line = numbers.get(integer(b, "id"));
                }
                if (line != null) show(line, b);
            }
            case "stopped" -> stopped(body);
            case "ev3.data" -> Ev3Console.offer(getSession().getProject(), configuration.program, body);
            default -> { }
        }
    }

    // ---------------------------------------------------------------- breakpoints

    @Override
    public XBreakpointHandler<?> @NotNull [] getBreakpointHandlers() {
        return handlers;
    }

    private static String pathOf(XLineBreakpoint<?> b) {
        return VfsUtilCore.urlToPath(b.getFileUrl());
    }

    private void change(XLineBreakpoint<?> b, boolean add) {
        synchronized (breakpoints) {
            final List<XLineBreakpoint<?>> list = breakpoints.computeIfAbsent(pathOf(b), k -> new ArrayList<>());
            list.remove(b);
            if (add) list.add(b);
            if (ready) send(pathOf(b));
        }
    }

    /** The protocol wants always all breakpoints of a file. */
    private CompletableFuture<?> send(String path) {
        final JsonArray wanted = new JsonArray();
        final List<XLineBreakpoint<?>> list;
        synchronized (breakpoints) {
            list = List.copyOf(breakpoints.getOrDefault(path, List.of()));
            for (XLineBreakpoint<?> b : list) {
                final JsonObject o = object("line", b.getLine() + 1);
                if (b.getConditionExpression() != null) o.addProperty("condition", b.getConditionExpression().getExpression());
                if (b.getSuspendPolicy() == SuspendPolicy.NONE) // it only writes and goes on
                    o.addProperty("logMessage", b.getLogExpressionObject() != null ? "{" + b.getLogExpressionObject().getExpression() + "}"
                        : "line " + (b.getLine() + 1) + " of " + path.substring(path.lastIndexOf('/') + 1));
                wanted.add(o);
            }
            if (target != null && target.getFile().getPath().equals(path)) wanted.add(object("line", target.getLine() + 1));
        }
        return dap.ask("setBreakpoints", object("source", object("path", java.nio.file.Path.of(path)), "breakpoints", wanted)).thenAccept(r -> {
            final List<JsonObject> answers = list(r, "breakpoints");
            for (int i = 0; i < list.size() && i < answers.size(); ++i) {
                synchronized (breakpoints) {
                    if (answers.get(i).has("id")) numbers.put(integer(answers.get(i), "id"), list.get(i));
                }
                show(list.get(i), answers.get(i));
            }
        });
    }

    private void show(XLineBreakpoint<?> b, JsonObject answer) {
        final boolean good = answer.has("verified") && answer.get("verified").getAsBoolean();
        final String text = text(answer, "message");
        getSession().updateBreakpointPresentation(b, good ? AllIcons.Debugger.Db_verified_breakpoint : AllIcons.Debugger.Db_invalid_breakpoint, text.isEmpty() ? null : text);
    }

    // ---------------------------------------------------------------- steps

    private void go(String command, XSuspendContext context) {
        dap.ask(command, object("threadId", context instanceof Context c ? c.thread : 1)).exceptionally(e -> {
            failed(e);
            return null;
        });
    }

    @Override
    public void startStepOver(@Nullable XSuspendContext context) {
        go("next", context);
    }

    @Override
    public void startStepInto(@Nullable XSuspendContext context) {
        go("stepIn", context);
    }

    @Override
    public void startStepOut(@Nullable XSuspendContext context) {
        go("stepOut", context);
    }

    @Override
    public void resume(@Nullable XSuspendContext context) {
        go("continue", context);
    }

    @Override
    public void startPausing() {
        go("pause", null);
    }

    @Override
    public void runToPosition(@NotNull XSourcePosition position, @Nullable XSuspendContext context) {
        target = position;
        send(position.getFile().getPath()).whenComplete((r, e) -> go("continue", context));
    }

    private void stopped(JsonObject body) {
        final long thread = thread(body, "threadId");
        if (target != null) {
            final String path = target.getFile().getPath();
            target = null;
            send(path);
        }
        dap.ask("threads", new JsonObject()).thenCombine(dap.ask("stackTrace", object("threadId", thread)), (threads, trace) -> {
            final Context context = new Context(thread, list(threads, "threads"), list(trace, "stackFrames"));
            final String reason = text(body, "reason");
            if (reason.equals("exception")) getSession().reportError(text(body, "text"));
            final XLineBreakpoint<?> hit = reason.equals("breakpoint") ? find(context.top()) : null;
            if (hit == null) {
                getSession().positionReached(context);
            } else if (hit.getLogExpressionObject() == null) {
                reached(hit, null, context);
            } else {
                dap.ask("evaluate", object("expression", hit.getLogExpressionObject().getExpression(), "frameId", context.top().id, "context", "watch"))
                    .whenComplete((r, e) -> reached(hit, e != null ? message(e) : text(r, "result"), context));
            }
            return null;
        }).exceptionally(e -> {
            failed(e);
            return null;
        });
    }

    private void failed(Throwable e) {
        final String text = message(e);
        if (!dap.over && !text.contains("the program has ended") && !text.contains("connection was lost")) getSession().reportError(text);
    }

    private void reached(XLineBreakpoint<?> b, String log, Context context) {
        if (!getSession().breakpointReached(b, log, context)) dap.ask("continue", object("threadId", context.thread));
    }

    private XLineBreakpoint<?> find(Frame frame) {
        if (frame == null || frame.position == null) return null;
        synchronized (breakpoints) {
            return breakpoints.getOrDefault(frame.position.getFile().getPath(), List.of()).stream()
                .filter(b -> b.getLine() == frame.position.getLine()).findFirst().orElse(null);
        }
    }

    // ---------------------------------------------------------------- threads, frames and variables

    private final class Context extends XSuspendContext {
        final long thread;
        private final Stack[] stacks;

        Context(long thread, List<JsonObject> threads, List<JsonObject> frames) {
            this.thread = thread;
            final List<Stack> all = new ArrayList<>();
            all.add(new Stack(thread, threads.stream().filter(t -> thread(t, "id") == thread).map(t -> text(t, "name")).findFirst().orElse("main"),
                frames.stream().map(Frame::new).toList()));
            for (JsonObject t : threads) if (thread(t, "id") != thread) all.add(new Stack(thread(t, "id"), text(t, "name"), null));
            stacks = all.toArray(Stack[]::new);
        }

        Frame top() {
            return (Frame) stacks[0].getTopFrame();
        }

        @Override
        public XExecutionStack getActiveExecutionStack() {
            return stacks[0];
        }

        @Override
        public XExecutionStack @NotNull [] getExecutionStacks() {
            return stacks;
        }
    }

    private final class Stack extends XExecutionStack {
        private final long thread;
        private final List<Frame> frames;

        Stack(long thread, String name, List<Frame> frames) {
            super(name);
            this.thread = thread;
            this.frames = frames;
        }

        @Override
        public @Nullable XStackFrame getTopFrame() {
            return frames == null || frames.isEmpty() ? null : frames.getFirst();
        }

        @Override
        public void computeStackFrames(int first, XStackFrameContainer container) {
            if (frames != null) {
                container.addStackFrames(frames.subList(Math.min(first, frames.size()), frames.size()), true);
                return;
            }
            dap.ask("stackTrace", object("threadId", thread)).whenComplete((r, e) -> {
                if (e != null) container.errorOccurred(message(e));
                else container.addStackFrames(list(r, "stackFrames").stream().skip(first).map(Frame::new).toList(), true);
            });
        }
    }

    private final class Frame extends XStackFrame {
        final int id;
        final XSourcePosition position;
        private final String name;

        Frame(JsonObject frame) {
            id = integer(frame, "id");
            name = text(frame, "name") + (integer(frame, "line") > 0 ? ":" + integer(frame, "line") : "");
            final String path = frame.has("source") && frame.get("source").isJsonObject() ? text(frame.getAsJsonObject("source"), "path") : "";
            final VirtualFile file = path.isEmpty() ? null : LocalFileSystem.getInstance().findFileByPath(path.replace('\\', '/'));
            position = file == null ? null : XDebuggerUtil.getInstance().createPosition(file, integer(frame, "line") - 1);
        }

        @Override
        public XSourcePosition getSourcePosition() {
            return position;
        }

        @Override
        public Object getEqualityObject() {
            return name.replaceFirst(":\\d+$", "");
        }

        @Override
        public void customizePresentation(@NotNull ColoredTextContainer c) {
            c.append(name, position == null ? SimpleTextAttributes.GRAYED_ATTRIBUTES : SimpleTextAttributes.REGULAR_ATTRIBUTES);
            if (position != null) c.append(", " + position.getFile().getName(), SimpleTextAttributes.GRAYED_ITALIC_ATTRIBUTES);
            c.setIcon(AllIcons.Debugger.Frame);
        }

        @Override
        public void computeChildren(@NotNull XCompositeNode node) {
            dap.ask("scopes", object("frameId", id)).whenComplete((r, e) -> {
                final List<JsonObject> scopes = e == null ? list(r, "scopes") : List.of();
                if (scopes.isEmpty()) {
                    if (e != null) node.setErrorMessage(message(e));
                    else node.addChildren(XValueChildrenList.EMPTY, true);
                    return;
                }
                final XValueChildrenList groups = new XValueChildrenList();
                for (JsonObject scope : scopes.subList(1, scopes.size())) groups.addBottomGroup(new XValueGroup(text(scope, "name")) {
                    @Override
                    public void computeChildren(@NotNull XCompositeNode inner) {
                        children(inner, integer(scope, "variablesReference"));
                    }
                });
                node.addChildren(groups, false);
                children(node, integer(scopes.getFirst(), "variablesReference"));
            });
        }

        @Override
        public XDebuggerEvaluator getEvaluator() {
            return new XDebuggerEvaluator() {
                @Override
                public void evaluate(@NotNull String expression, @NotNull XEvaluationCallback callback, @Nullable XSourcePosition at) {
                    dap.ask("evaluate", object("expression", expression, "frameId", id, "context", "watch")).whenComplete((r, e) -> {
                        if (e != null) {
                            callback.errorOccurred(message(e));
                            return;
                        }
                        r.addProperty("name", expression);
                        r.addProperty("value", text(r, "result"));
                        callback.evaluated(new Variable(r, 0));
                    });
                }
            };
        }
    }

    private void children(XCompositeNode node, int reference) {
        dap.ask("variables", object("variablesReference", reference)).whenComplete((r, e) -> {
            if (e != null) {
                node.setErrorMessage(message(e));
                return;
            }
            final XValueChildrenList all = new XValueChildrenList();
            for (JsonObject v : list(r, "variables")) all.add(new Variable(v, reference));
            node.addChildren(all, true);
        });
    }

    private final class Variable extends XNamedValue {
        private final JsonObject variable;
        private final int parent;

        Variable(JsonObject variable, int parent) {
            super(text(variable, "name"));
            this.variable = variable;
            this.parent = parent;
        }

        @Override
        public void computePresentation(@NotNull XValueNode node, @NotNull XValuePlace place) {
            final boolean more = integer(variable, "variablesReference") > 0;
            final String type = text(variable, "type");
            node.setPresentation(more ? AllIcons.Nodes.Variable : AllIcons.Debugger.Db_primitive, type.isEmpty() ? null : type, text(variable, "value"), more);
        }

        @Override
        public void computeChildren(@NotNull XCompositeNode node) {
            children(node, integer(variable, "variablesReference"));
        }

        @Override
        public @Nullable String getEvaluationExpression() {
            return text(variable, "evaluateName").isEmpty() ? null : text(variable, "evaluateName");
        }

        @Override
        public @Nullable XValueModifier getModifier() {
            return parent == 0 ? null : new XValueModifier() {
                @Override
                public void setValue(@NotNull XExpression expression, @NotNull XModificationCallback callback) {
                    dap.ask("setVariable", object("variablesReference", parent, "name", text(variable, "name"), "value", expression.getExpression()))
                        .whenComplete((r, e) -> {
                            if (e != null) callback.errorOccurred(message(e));
                            else callback.valueModified();
                        });
                }

                @Override
                public String getInitialValueEditorText() {
                    return integer(variable, "variablesReference") > 0 ? null : text(variable, "value");
                }
            };
        }
    }

    // ---------------------------------------------------------------- parts for plugin.xml

    private static final class Editors extends XDebuggerEditorsProvider {
        @Override
        public @NotNull FileType getFileType() {
            return PlainTextFileType.INSTANCE;
        }

        @Override
        public @NotNull Document createDocument(@NotNull Project project, @NotNull XExpression expression, @Nullable XSourcePosition position, @NotNull EvaluationMode mode) {
            return EditorFactory.getInstance().createDocument(expression.getExpression());
        }
    }

    public static final class Runner extends GenericProgramRunner<RunnerSettings> {
        @Override
        public @NotNull String getRunnerId() {
            return "Ev3Debug";
        }

        @Override
        public boolean canRun(@NotNull String executor, @NotNull RunProfile profile) {
            return executor.equals(DefaultDebugExecutor.EXECUTOR_ID) && profile instanceof Ev3Configuration;
        }

        @Override
        protected RunContentDescriptor doExecute(@NotNull RunProfileState state, @NotNull ExecutionEnvironment environment) throws ExecutionException {
            FileDocumentManager.getInstance().saveAllDocuments();
            return start(environment, new XDebugProcessStarter() {
                @Override
                public @NotNull XDebugProcess start(@NotNull XDebugSession session) throws ExecutionException {
                    return new Ev3Debugger(session, (Ev3Configuration) environment.getRunProfile());
                }
            });
        }

        /**
         * In new versions a session is started with XDebuggerManager.newSessionBuilder(starter).environment(e).startSession(), the old
         * way reports an error there. 2025.3, which the plugin is compiled with, does not have it.
         */
        private static RunContentDescriptor start(ExecutionEnvironment environment, XDebugProcessStarter starter) throws ExecutionException {
            final XDebuggerManager manager = XDebuggerManager.getInstance(environment.getProject());
            final Method create;
            try {
                create = XDebuggerManager.class.getMethod("newSessionBuilder", XDebugProcessStarter.class);
            } catch (NoSuchMethodException older) {
                return manager.startSession(environment, starter).getRunContentDescriptor();
            }
            try {
                final Class<?> type = create.getReturnType();
                Object builder = create.invoke(manager, starter);
                builder = type.getMethod("environment", ExecutionEnvironment.class).invoke(builder, environment);
                final Method run = type.getMethod("startSession");
                return (RunContentDescriptor) run.getReturnType().getMethod("getRunContentDescriptor").invoke(run.invoke(builder));
            } catch (InvocationTargetException e) {
                throw e.getCause() instanceof ExecutionException x ? x : new ExecutionException(e.getCause());
            } catch (ReflectiveOperationException e) {
                throw new ExecutionException(e);
            }
        }
    }

    /** For Python and C++ in an IDE that does not know these languages */
    public static final class LineBreakpoints extends XLineBreakpointType<XBreakpointProperties> {
        private static final Set<String> KINDS = Set.of("py", "c", "cc", "cpp", "cxx", "h", "hpp");

        public LineBreakpoints() {
            super("ev3-line", "EV3 Line Breakpoints");
        }

        @Override
        public @Nullable XBreakpointProperties createBreakpointProperties(@NotNull VirtualFile file, int line) {
            return null;
        }

        @Override
        public boolean canPutAt(@NotNull VirtualFile file, int line, @NotNull Project project) {
            if (file.getExtension() == null || !KINDS.contains(file.getExtension())) return false;
            for (XBreakpointType<?, ?> type : EXTENSION_POINT_NAME.getExtensionList())
                if (type != this && type instanceof XLineBreakpointType<?> other && other.canPutAt(file, line, project)) return false;
            return true;
        }

        @Override
        public XDebuggerEditorsProvider getEditorsProvider(@NotNull XLineBreakpoint<XBreakpointProperties> breakpoint, @NotNull Project project) {
            return EDITORS;
        }
    }
}
