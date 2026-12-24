// EV3 Bricked OS for VS Code. All work is done by the tool ev3 (ev3.pyz), which is inside.
'use strict';
const vscode = require('vscode');
const cp = require('child_process');
const path = require('path');
const fs = require('fs');
const os = require('os');

let tool, output, python;
let state = { bricks: [], problem: '' };
const changed = new vscode.EventEmitter(), finished = new vscode.EventEmitter();
const current = () => state.bricks.find(b => b.current);

// ---------------------------------------------------------------- the tool ev3

function findPython() {
    if (python) return python;
    const chosen = vscode.workspace.getConfiguration('ev3').get('python');
    const tries = chosen ? [[chosen]] : process.platform === 'win32' ? [['py', '-3'], ['python'], ['python3']] : [['python3'], ['python']];
    for (const t of tries) {
        const r = cp.spawnSync(t[0], [...t.slice(1), '-c', 'import sys; sys.exit(sys.version_info < (3, 9))'], { windowsHide: true, timeout: 10000 });
        if (r.status === 0) return python = t;
    }
    throw new Error('Python 3.9 or newer was not found. Install it from python.org or set ev3.python.');
}

function spawn(args, options = {}) {
    const p = findPython();
    return cp.spawn(p[0], [...p.slice(1), tool, ...args], { windowsHide: true, ...options });
}

// Runs a command and returns its output.
function ev3(args, input) {
    return new Promise((resolve, reject) => {
        const child = spawn(args);
        const out = [], err = [];
        child.stdout.on('data', d => out.push(d));
        child.stderr.on('data', d => err.push(d));
        child.on('error', reject);
        child.on('close', code => {
            if (code === 0) return resolve(Buffer.concat(out));
            const text = Buffer.concat(err).toString().trim();
            reject(new Error(text.replace(/^ev3: /m, '') || `ev3 ${args[0]}: ${code}`));
        });
        child.stdin.end(input);
    });
}

// Calls line() for every line of a command that never ends. Returns a function that ends it.
function follow(args, line, ended) {
    let child, rest = '', stopped = false, timer;
    const start = () => {
        try { child = spawn(args); } catch (e) { output.appendLine(e.message); return; }
        child.stdout.setEncoding('utf8');
        child.stdout.on('data', d => {
            const lines = (rest + d).split('\n');
            rest = lines.pop();
            for (const l of lines) {
                let value;
                try { value = JSON.parse(l); } catch { continue; }
                if (!value.error) line(value); // otherwise the brick is gone, the status says it
            }
        });
        child.stderr.on('data', () => { });
        child.on('error', () => { });
        child.on('close', () => {
            rest = '';
            if (stopped) return;
            if (ended) ended();
            timer = setTimeout(start, 3000);
        });
        child.stdin.end();
    };
    start();
    return () => { stopped = true; clearTimeout(timer); if (child) child.kill(); };
}

// ---------------------------------------------------------------- running

function targetOf(uri) {
    if (uri instanceof vscode.Uri) return uri.fsPath;
    const editor = vscode.window.activeTextEditor;
    if (editor && editor.document.uri.scheme === 'file') return editor.document.uri.fsPath;
    const folder = vscode.workspace.workspaceFolders?.[0];
    if (folder) return folder.uri.fsPath;
    throw new Error('Open a program first.');
}

async function run(uri, noDebug = true) {
    const program = targetOf(uri);
    if (noDebug && inTerminal()) {
        if (vscode.workspace.getConfiguration('ev3').get('saveBeforeRun')) await vscode.workspace.saveAll(false);
        return openConsole(program);
    }
    const folder = vscode.workspace.getWorkspaceFolder(vscode.Uri.file(program));
    await vscode.debug.startDebugging(folder, { type: 'ev3', request: 'launch', name: path.basename(program), program }, { noDebug });
}

const inTerminal = () => vscode.workspace.getConfiguration('ev3').get('console') !== 'debugConsole';

// A terminal with a program of the brick: its output, and lines that the user writes for it.
// The program does not depend on it. When the connection is lost, the tool finds the program again.
class Console {
    constructor(title, args, program) {
        Object.assign(this, { title, args, program, line: [], over: true });
        this.writer = new vscode.EventEmitter();
        this.closer = new vscode.EventEmitter();
        this.onDidWrite = this.writer.event;
        this.onDidClose = this.closer.event;
    }
    write(text) { this.writer.fire(text.replace(/\r?\n/g, '\r\n')); }
    open() { this.start(); }
    start() {
        this.report = path.join(os.tmpdir(), `ev3-${process.pid}-${Date.now()}.json`);
        const [what, ...rest] = this.args;
        let child;
        try {
            child = spawn([what, '--console', 'xterm', '--report', this.report, ...rest], { cwd: this.program ? path.dirname(this.program) : undefined });
        } catch (e) { return this.write(`${e.message}\n`); }
        Object.assign(this, { child, over: false, line: [], stopping: false });
        let messages = '', marked = !this.program;
        const compiled = () => { if (!marked) { marked = true; mark(this.program, messages); } };
        child.stdout.setEncoding('utf8').on('data', d => this.write(d));
        child.stderr.setEncoding('utf8').on('data', d => {
            if (!marked) messages = (messages + d).slice(-100000);
            if (/ runs on /.test(messages)) compiled();
            this.write(`\x1b[2m${d}\x1b[22m`);
        });
        child.stdin.on('error', () => { }); // it has just ended
        child.on('error', e => this.write(`${e.message}\n`));
        child.on('close', () => {
            if (this.child !== child) return;
            this.over = true;
            compiled();
            this.write(`\x1b[2m${this.args[0] === 'attach' ? '' : 'Enter starts it again.'}\x1b[22m\n`);
            let done;
            try { done = JSON.parse(fs.readFileSync(this.report, 'utf8')); fs.rmSync(this.report); } catch { } // it was not started
            finished.fire();
            if (done?.files.length) offerData(this.program, done.files, done.brick);
            this.ended?.();
        });
    }
    // The program says goodbye by itself. Without the brick only the terminal ends.
    stop() {
        if (this.over) return;
        if (this.stopping) return this.child.kill();
        this.stopping = true;
        ev3(['stop', '--wait', '1']).catch(() => this.child.kill());
    }
    close() { if (!this.over) this.child.kill(); this.closed = true; }
    async restart() {
        if (!this.over) await new Promise(resolve => { this.ended = resolve; this.stop(); });
        this.ended = undefined;
        this.write('\x1bc');
        this.start();
    }
    handleInput(data) {
        if (data.startsWith('\x1b')) return; // arrows and other keys that a line does not know
        for (const c of data) {
            if (c === '\x03') { this.write('^C\n'); this.stop(); }
            else if (this.over) { if (c === '\r' && this.args[0] !== 'attach') return void this.restart(); }
            else if (c === '\x04') this.child.stdin.end();
            else if (c === '\r' || c === '\n') {
                this.write('\n');
                this.child.stdin.write(this.line.join('') + '\n');
                this.line = [];
            } else if (c === '\x7f' || c === '\b') { if (this.line.pop() !== undefined) this.write('\b \b'); }
            else if (c >= ' ' || c === '\t') { this.line.push(c); this.write(c); }
        }
    }
}

const consoles = new Map();
function openTerminal(key, title, args, program) {
    const old = consoles.get(key);
    if (old && !old.pty.closed) {
        old.pty.args = args;
        old.terminal.show(true);
        return old.pty.restart();
    }
    const pty = new Console(title, args, program);
    const terminal = vscode.window.createTerminal({ name: title, pty, iconPath: new vscode.ThemeIcon('circuit-board') });
    consoles.set(key, { pty, terminal });
    terminal.show();
}
const openConsole = (program, args = [], brick) =>
    openTerminal(program, `EV3: ${path.basename(program)}`, ['run', ...(brick ? ['--brick', brick] : []), program, ...args], program);

// Files that a program has written stay on the brick. Here they can be copied next to the program.
async function offerData(program, files, brick) {
    const how = vscode.workspace.getConfiguration('ev3').get('data');
    if (how === 'never') return;
    const names = files.slice(0, 3).join(', ') + (files.length > 3 ? ` and ${files.length - 3} more` : '');
    if (how !== 'always' && await vscode.window.showInformationMessage(`The program has written ${names}.`, 'Download') !== 'Download') return;
    try {
        const near = program ? (fs.statSync(program).isDirectory() ? program : path.dirname(program)) : vscode.workspace.workspaceFolders?.[0]?.uri.fsPath || os.homedir();
        let to;
        for (const f of files) {
            to = path.join(near, 'ev3-data', ...f.split('/').filter(p => p && p !== '..'));
            fs.mkdirSync(path.dirname(to), { recursive: true });
            await ev3(['get', ...(brick ? ['--brick', brick] : []), f, to]);
        }
        if (files.length === 1) await vscode.commands.executeCommand('vscode.open', vscode.Uri.file(to));
        else vscode.window.setStatusBarMessage(`$(check) ${files.length} files are in ev3-data`, 5000);
    } catch (e) { vscode.window.showErrorMessage(`EV3: ${e.message}`); }
}

// Errors of the compilers are shown in the source.
let problems;
function mark(program, text) {
    const found = new Map();
    const base = path.dirname(program);
    for (const l of text.split(/\r?\n/)) {
        const m = /^(.+?\.(?:java|c|cc|cpp|cxx|h|hpp)):(\d+)(?::(\d+))?: (?:fatal )?(error|warning): (.*)$/.exec(l);
        if (!m) continue;
        // paths of a compiler that runs in WSL
        const file = path.resolve(base, m[1].replace(/^\/mnt\/([a-z])\//, (_, d) => d + ':/'));
        const at = new vscode.Position(m[2] - 1, m[3] ? m[3] - 1 : 0);
        const d = new vscode.Diagnostic(new vscode.Range(at, at.with(undefined, 999)), m[5],
            m[4] === 'warning' ? vscode.DiagnosticSeverity.Warning : vscode.DiagnosticSeverity.Error);
        d.source = 'EV3';
        found.set(file, [...(found.get(file) || []), d]);
    }
    problems.clear();
    for (const [file, list] of found) problems.set(vscode.Uri.file(file), list);
    if (found.size) vscode.commands.executeCommand('workbench.actions.view.problems');
}

// The green triangle, F5 and the breakpoints are the work of "ev3 dap", which speaks the Debug Adapter Protocol.
const debugAdapter = {
    createDebugAdapterDescriptor(session) {
        const p = findPython();
        return new vscode.DebugAdapterExecutable(p[0], [...p.slice(1), tool, 'dap'], { cwd: path.dirname(session.configuration.program || '.') });
    },
};
const debugTracker = {
    createDebugAdapterTracker(session) {
        let text = '';
        return {
            onDidSendMessage(m) {
                if (m.type === 'event' && m.event === 'output' && m.body.category !== 'stdout') text = (text + m.body.output).slice(-100000);
                if (m.type === 'event' && m.event === 'ev3.data') offerData(session.configuration.program, m.body.files, m.body.brick);
                // the compiler has finished
                if (m.type === 'response' && m.command === 'launch') mark(session.configuration.program, text + (m.message ? `\n${m.message}` : ''));
            },
        };
    },
};

const debugProvider = {
    provideDebugConfigurations: () => [{ type: 'ev3', request: 'launch', name: 'EV3', program: '${workspaceFolder}' }],
    resolveDebugConfiguration(_, c) { // F5 without launch.json
        if (!c.type) {
            const editor = vscode.window.activeTextEditor;
            if (!editor) return undefined;
            Object.assign(c, { type: 'ev3', request: 'launch', name: 'EV3', program: '${file}' });
        }
        c.program ??= '${file}';
        c.internalConsoleOptions ??= 'openOnSessionStart';
        return c;
    },
    async resolveDebugConfigurationWithSubstitutedVariables(_, c) {
        if (vscode.workspace.getConfiguration('ev3').get('saveBeforeRun')) await vscode.workspace.saveAll(false);
        if (c.noDebug && inTerminal() && c.program) { // Ctrl+F5
            openConsole(c.program, c.args, c.brick);
            return undefined;
        }
        return c;
    },
};

// ---------------------------------------------------------------- side bar

const HOW = { usb: ['USB', 'plug'], wifi: ['Wi-Fi', 'rss'], bluetooth: ['Bluetooth', 'radio-tower'] };

class Bricks {
    constructor() {
        this.emitter = new vscode.EventEmitter();
        this.onDidChangeTreeData = this.emitter.event;
        this.live = undefined;
    }
    // Motors and sensors are read only while somebody can see them.
    update(visible) {
        const serial = (visible && current()?.serial) || undefined;
        if (serial !== this.serial) {
            this.serial = serial;
            this.stop?.();
            this.live = this.stop = undefined;
            let drawn = 0;
            if (serial) this.stop = live.use(s => {
                this.live = s;
                if (Date.now() - drawn > 450) { drawn = Date.now(); this.emitter.fire(); } // a tree is slow
            });
        }
        this.emitter.fire();
    }
    getTreeItem(i) { return i; }
    getChildren(parent) {
        if (!parent) {
            if (!state.bricks.length) return [];
            return state.bricks.map(b => {
                const i = new vscode.TreeItem(b.name, b.current ? vscode.TreeItemCollapsibleState.Expanded : vscode.TreeItemCollapsibleState.None);
                i.id = b.serial;
                i.brick = b;
                i.contextValue = 'brick';
                i.description = HOW[b.transport][0] + (b.battery == null ? '' : `, ${b.battery} %`);
                i.iconPath = new vscode.ThemeIcon(HOW[b.transport][1], b.current ? new vscode.ThemeColor('charts.green') : undefined);
                i.tooltip = `${b.name}\n${b.serial}${b.os ? `\nBricked OS ${b.os}` : ''}${b.kernel ? `\nLinux ${b.kernel}` : ''}${b.address ? `\n${b.address}` : ''}`;
                return i;
            });
        }
        if (!parent.brick?.current || !this.live) return [];
        const row = (label, description, icon) => {
            const i = new vscode.TreeItem(label);
            Object.assign(i, { description, iconPath: new vscode.ThemeIcon(icon) });
            return i;
        };
        const l = this.live;
        return [
            row('Battery', `${l.battery.percent} %  ${(l.battery.mv / 1000).toFixed(2)} V`, 'zap'),
            Object.assign(row('Program', l.program || 'none', l.program ? 'debug-start' : 'circle-outline'), { contextValue: l.program ? 'running' : undefined }),
            ...l.motors.filter(m => m.name).map(m => row(`Motor ${m.port}`, `${m.position}°  ${m.speed}°/s${m.stalled ? '  stalled' : ''}`, 'settings-gear')),
            ...l.sensors.filter(s => s.name).map(s => row(`Sensor ${s.port}`, `${s.mode}  ${s.values.join(' ')} ${s.units}`, 'eye')),
        ];
    }
}

const kinds = { program: /\.(py|jar|sh)$/i };

class Files {
    constructor() {
        this.emitter = new vscode.EventEmitter();
        this.onDidChangeTreeData = this.emitter.event;
        this.dropMimeTypes = ['text/uri-list'];
        this.dragMimeTypes = [];
    }
    refresh() { this.emitter.fire(); }
    getTreeItem(i) { return i; }
    async getChildren(parent) {
        if (!current()) return [];
        const base = parent ? parent.path + '/' : '';
        let list;
        try { list = JSON.parse(await ev3(['ls', '--wait', '3', '--json', parent?.path || ''])); } catch (e) { output.appendLine(e.message); return []; }
        return list.map(f => {
            const i = new vscode.TreeItem(f.name, f.folder ? vscode.TreeItemCollapsibleState.Collapsed : vscode.TreeItemCollapsibleState.None);
            i.path = base + f.name;
            i.id = i.path;
            i.contextValue = f.folder ? 'folder' : f.program || kinds.program.test(f.name) ? 'program' : 'file';
            i.resourceUri = vscode.Uri.from({ scheme: 'ev3', path: '/' + i.path });
            if (!f.folder) {
                i.description = f.size < 1024 ? `${f.size} B` : `${(f.size / 1024).toFixed(f.size < 10240 ? 1 : 0)} kB`;
                if (!/\.(jar|so|a|wav|png|bin)$/i.test(f.name) && !(f.program && !f.name.includes('.')))
                    i.command = { command: 'vscode.open', title: 'Open', arguments: [i.resourceUri] };
            }
            return i;
        });
    }
    // Files that are dropped here are uploaded.
    async handleDrop(target, data) {
        const list = await data.get('text/uri-list')?.asString();
        const folder = !target ? '' : target.contextValue === 'folder' ? target.path : path.posix.dirname(target.path);
        for (const line of (list || '').split(/\r?\n/).filter(Boolean)) {
            const uri = vscode.Uri.parse(line);
            if (uri.scheme !== 'file' || fs.statSync(uri.fsPath).isDirectory()) continue;
            await ev3(['push', uri.fsPath, path.posix.join(folder, path.basename(uri.fsPath))]);
        }
        this.refresh();
    }
}

// The folder with programs as ev3:/
class BrickFiles {
    constructor(files) {
        this.files = files;
        this.emitter = new vscode.EventEmitter();
        this.onDidChangeFile = this.emitter.event;
    }
    name(uri) { return uri.path.replace(/^\/+/, ''); }
    watch() { return { dispose() { } }; }
    async list(folder) {
        try { return JSON.parse(await ev3(['ls', '--json', folder])); }
        catch (e) { throw /is not a folder/.test(e.message) ? vscode.FileSystemError.FileNotFound(folder) : vscode.FileSystemError.Unavailable(e.message); }
    }
    async stat(uri) {
        const name = this.name(uri);
        if (!name) return { type: vscode.FileType.Directory, ctime: 0, mtime: 0, size: 0 };
        const parent = path.posix.dirname(name);
        const f = (await this.list(parent === '.' ? '' : parent)).find(e => e.name === path.posix.basename(name));
        if (!f) throw vscode.FileSystemError.FileNotFound(uri);
        return { type: f.folder ? vscode.FileType.Directory : vscode.FileType.File, ctime: 0, mtime: f.time * 1000, size: f.size };
    }
    async readDirectory(uri) { return (await this.list(this.name(uri))).map(f => [f.name, f.folder ? vscode.FileType.Directory : vscode.FileType.File]); }
    async readFile(uri) { return await ev3(['cat', this.name(uri)]); }
    async writeFile(uri, content, { create, overwrite }) {
        const old = await this.stat(uri).catch(() => undefined);
        if (!old && !create) throw vscode.FileSystemError.FileNotFound(uri);
        if (old && create && !overwrite) throw vscode.FileSystemError.FileExists(uri);
        const temporary = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'ev3-')), 'file');
        try {
            fs.writeFileSync(temporary, content);
            await ev3(['push', temporary, this.name(uri)]);
        } finally { fs.rmSync(path.dirname(temporary), { recursive: true }); }
        this.done(uri, old ? vscode.FileChangeType.Changed : vscode.FileChangeType.Created);
    }
    async createDirectory(uri) { await ev3(['mkdir', this.name(uri)]); this.done(uri, vscode.FileChangeType.Created); }
    async delete(uri) { await ev3(['rm', this.name(uri)]); this.done(uri, vscode.FileChangeType.Deleted); }
    async rename(from, to, { overwrite }) {
        if (!overwrite && await this.stat(to).catch(() => undefined)) throw vscode.FileSystemError.FileExists(to);
        await ev3(['mv', this.name(from), this.name(to)]);
        this.done(from, vscode.FileChangeType.Deleted);
        this.done(to, vscode.FileChangeType.Created);
    }
    done(uri, type) { this.emitter.fire([{ type, uri }]); this.files.refresh(); }
}

// ---------------------------------------------------------------- the brick: display, buttons, motors and sensors

// One process reads for everybody who looks, Bluetooth is slow.
function shared(args) {
    const users = new Set();
    let stop, last;
    const start = () => { last = undefined; stop = follow(args, s => { last = s; users.forEach(u => u(s)); }); };
    const end = () => { stop?.(); stop = undefined; };
    return {
        use(user) {
            users.add(user);
            if (!stop) start(); else if (last) user(last);
            return () => { if (users.delete(user) && !users.size) end(); };
        },
        restart() { if (stop) { end(); start(); } }, // for another brick
    };
}
const live = shared(['watch', '--json', '--interval', '200']), screen = shared(['screen', '--json', '--follow', '250']);

// Parts of the brick that the user wants to see
const PARTS = { display: 'Display', buttons: 'Buttons', ports: 'Motors and sensors' };
const parts = () => Object.fromEntries(Object.keys(PARTS).map(p => [p, vscode.workspace.getConfiguration('ev3').get(`show.${p}`) !== false]));

async function chooseParts() {
    const now = parts();
    const items = Object.entries(PARTS).map(([id, label]) => ({ id, label, picked: now[id] }));
    const wanted = await vscode.window.showQuickPick(items, { title: 'What to show of the brick', canPickMany: true });
    if (!wanted) return;
    for (const { id } of items) {
        const on = wanted.some(w => w.id === id);
        if (on !== now[id]) await vscode.workspace.getConfiguration('ev3').update(`show.${id}`, on, vscode.ConfigurationTarget.Global);
    }
}

function showBrick(context, webview, isVisible, onVisible, onDispose) {
    const media = vscode.Uri.joinPath(context.extensionUri, 'media');
    webview.options = { enableScripts: true, localResourceRoots: [media] };
    let stops = [], shown, ready = false;
    const update = () => {
        const b = ready && isVisible() ? current() : undefined;
        if (ready && isVisible()) webview.postMessage(b ? { name: b.name } : { off: state.problem || 'No brick is connected. Connect the USB cable, or pair it once over Bluetooth.' });
        const { display } = parts(), now = b && b.serial + display;
        if (now === shown) return;
        shown = now;
        stops.forEach(s => s());
        stops = b ? [live.use(s => webview.postMessage({ state: s })), ...(display ? [screen.use(s => webview.postMessage({ screen: s }))] : [])] : []; // a picture that nobody sees would slow Bluetooth down
    };
    webview.onDidReceiveMessage(m => {
        if (m.ready) { ready = true; shown = undefined; webview.postMessage({ parts: parts() }); update(); }
        if (m.key && current()) ev3(['key', '--wait', '1', m.key, String(m.time)]).catch(e => output.appendLine(e.message)); // the panel shows by itself that the brick is gone
        if (m.stop) vscode.commands.executeCommand('ev3.stop');
    });
    webview.html = fs.readFileSync(path.join(media.fsPath, 'panel.html'), 'utf8').replaceAll('NONCE', require('crypto').randomBytes(16).toString('hex'));
    onVisible(update);
    const listener = changed.event(update);
    const settings = vscode.workspace.onDidChangeConfiguration(e => { if (e.affectsConfiguration('ev3.show')) { webview.postMessage({ parts: parts() }); update(); } });
    onDispose(() => { listener.dispose(); settings.dispose(); stops.forEach(s => s()); stops = []; });
}

let panel;
function openPanel(context) {
    if (panel) return panel.reveal();
    panel = vscode.window.createWebviewPanel('ev3.panel', 'EV3', vscode.ViewColumn.Beside, { enableScripts: true, retainContextWhenHidden: true });
    panel.iconPath = { light: vscode.Uri.joinPath(context.extensionUri, 'media', 'ev3-light.svg'), dark: vscode.Uri.joinPath(context.extensionUri, 'media', 'ev3.svg') };
    const p = panel;
    showBrick(context, p.webview, () => p.visible, f => p.onDidChangeViewState(f), f => p.onDidDispose(f));
    panel.onDidDispose(() => { panel = undefined; });
}

// ---------------------------------------------------------------- updates of the brick

const looked = new Set();
const UPDATE_NOTE = 'The brick restarts. Your programs and settings stay. When the new version does not work, the old one comes back.';

// A long command with --json, which prints its steps. Returns the last one.
function steps(title, installing, args) {
    return vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title }, progress => new Promise((resolve, reject) => {
        const child = spawn(args);
        let rest = '', errors = '', last = {};
        child.stdout.setEncoding('utf8').on('data', d => {
            const lines = (rest + d).split('\n');
            rest = lines.pop();
            for (const l of lines) {
                let s;
                try { s = JSON.parse(l); } catch { continue; }
                last = s;
                progress.report({ message: s.step === 'installing' ? installing : `${s.step} ${s.percent} %` });
            }
        });
        child.stderr.on('data', d => errors += d);
        child.on('error', reject);
        child.on('close', code => code ? reject(new Error(errors.trim().replace(/^ev3: /m, '') || `ev3 ${args[0]}: ${code}`)) : resolve(last));
        child.stdin.end();
    }));
}

async function update(args) {
    const last = await steps('EV3 update', 'the brick installs it and restarts', ['update', '--json', '--yes', ...args]);
    vscode.window.showInformationMessage(`The brick has version ${last.version}.`);
}

async function lookForUpdate(context, brick, quiet) {
    const project = vscode.workspace.getConfiguration('ev3').get('updates');
    if (!brick) return;
    if (project) await ev3(['update', '--source', project]);
    const found = JSON.parse(await ev3(['update', '--check', '--json', '--brick', brick.serial]));
    if (!found.available) {
        if (!quiet) vscode.window.showInformationMessage(!found.source ? 'Choose the project on GitHub with the updates in the settings (ev3.updates), or install a file.' : `${brick.name} has the newest version (${found.installed}).`);
        return;
    }
    const { version, page } = found.release;
    if (quiet && context.globalState.get('skip') === version) return;
    const answer = await vscode.window.showInformationMessage(`${brick.name}: version ${version} of the system is available (now ${found.installed}). Install it?`, 'Install', "What's new", 'Skip this version');
    if (answer === "What's new") await vscode.env.openExternal(vscode.Uri.parse(page));
    if (answer === 'Skip this version') await context.globalState.update('skip', version);
    if (answer === 'Install' && await vscode.window.showWarningMessage(`Install ${version} on ${brick.name}?`, { modal: true, detail: UPDATE_NOTE }, 'Install')) await update(['--brick', brick.serial]);
}

// ---------------------------------------------------------------- commands

async function newProject() {
    const language = await vscode.window.showQuickPick([
        { label: 'Python', id: 'python', description: 'all libraries' },
        { label: 'MicroPython', id: 'micropython', description: 'starts faster, needs less memory' },
        { label: 'Java', id: 'java', description: 'dev.bricked' },
        { label: 'C++', id: 'cpp', description: 'the fastest one, needs arm-linux-gnueabi-g++' }], { title: 'New EV3 project: language' });
    if (!language) return;
    const parent = await vscode.window.showOpenDialog({ canSelectFolders: true, canSelectFiles: false, openLabel: 'Create here', title: 'Where shall the project be?' });
    if (!parent) return;
    const name = await vscode.window.showInputBox({ title: 'New EV3 project: name', value: 'robot', validateInput: v => /^[\w-][\w .-]*$/.test(v) ? undefined : 'Use letters, digits, spaces and dashes.' });
    if (!name) return;
    const folder = vscode.Uri.joinPath(parent[0], name);
    await ev3(['new', language.id, folder.fsPath]);
    await vscode.commands.executeCommand('vscode.openFolder', folder, { forceNewWindow: !!vscode.workspace.workspaceFolders });
}

function terminal(name, args) {
    const p = findPython();
    vscode.window.createTerminal({ name, shellPath: p[0], shellArgs: [...p.slice(1), tool, ...args], iconPath: new vscode.ThemeIcon('circuit-board') }).show();
}

function activate(context) {
    output = vscode.window.createOutputChannel('EV3');
    tool = path.join(context.extensionPath, 'ev3.pyz');
    problems = vscode.languages.createDiagnosticCollection('ev3');
    const bricks = new Bricks(), files = new Files();
    const bricksView = vscode.window.createTreeView('ev3.bricks', { treeDataProvider: bricks });
    const filesView = vscode.window.createTreeView('ev3.files', { treeDataProvider: files, dragAndDropController: files });
    const bar = vscode.window.createStatusBarItem('ev3', vscode.StatusBarAlignment.Left, 5);
    bar.name = 'EV3';
    bar.command = 'ev3.choose';
    const draw = () => {
        const b = current();
        bar.text = b ? `$(circuit-board) ${b.name} $(${HOW[b.transport][1]})${b.battery == null ? '' : ` ${b.battery} %`}` : '$(circuit-board) EV3 $(debug-disconnect)';
        bar.tooltip = b ? `${b.name}: ${HOW[b.transport][0]}${b.battery == null ? '' : `, battery ${b.battery} %`}` : state.problem || 'No brick is connected. It is looked for all the time.';
        bar.backgroundColor = b?.battery < 15 ? new vscode.ThemeColor('statusBarItem.warningBackground') : undefined;
        bar.show();
    };
    draw();

    let last;
    const stopStatus = follow(['status', '--follow', '--json'], s => {
        state = s;
        draw();
        bricks.update(bricksView.visible);
        if (current()?.serial !== last) { last = current()?.serial; files.refresh(); live.restart(); screen.restart(); }
        changed.fire();
        const b = current();
        if (b?.os && !looked.has(b.serial)) { looked.add(b.serial); lookForUpdate(context, b, true).catch(e => output.appendLine(e.message)); }
    });
    bricksView.onDidChangeVisibility(e => bricks.update(e.visible));

    const command = (id, f) => context.subscriptions.push(vscode.commands.registerCommand(id, async (...a) => {
        try { return await f(...a); } catch (e) { vscode.window.showErrorMessage(`EV3: ${e.message}`); }
    }));
    command('ev3.run', uri => run(uri));
    command('ev3.debug', uri => run(uri, false));
    command('ev3.push', async uri => {
        await vscode.workspace.saveAll(false);
        const file = targetOf(uri);
        await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `EV3: uploading ${path.basename(file)}` }, () => ev3(['push', file]));
        vscode.window.setStatusBarMessage(`$(check) ${path.basename(file)} is on the brick`, 4000);
        files.refresh();
    });
    command('ev3.stop', () => ev3(['stop']));
    command('ev3.new', newProject);
    command('ev3.show', chooseParts);
    command('ev3.panel', () => openPanel(context));
    command('ev3.shell', () => terminal('EV3', ['shell']));
    command('ev3.logs', async () => { output.clear(); output.append((await ev3(['logs'])).toString()); output.show(); });
    command('ev3.screen', async () => {
        const to = await vscode.window.showSaveDialog({ filters: { PNG: ['png'] }, defaultUri: vscode.Uri.file(path.join(vscode.workspace.workspaceFolders?.[0].uri.fsPath || os.homedir(), 'ev3.png')) });
        if (!to) return;
        await ev3(['screen', to.fsPath]);
        await vscode.commands.executeCommand('vscode.open', to);
    });
    command('ev3.choose', async item => {
        let id = item?.brick?.serial;
        if (!id) {
            const pick = await vscode.window.showQuickPick([
                ...state.bricks.map(b => ({ label: b.name, description: HOW[b.transport][0], id: b.serial, picked: b.current })),
                { label: '$(sync) Any brick', id: 'auto', description: 'cable first, then Wi-Fi and Bluetooth' },
                { label: '$(radio-tower) Pair over Bluetooth', id: 'pair' }], { title: 'EV3' });
            if (!pick) return;
            if (pick.id === 'pair') return vscode.commands.executeCommand('ev3.bluetooth');
            id = pick.id;
        }
        await ev3(['use', id]);
    });
    command('ev3.forget', async item => {
        if (item?.brick && await vscode.window.showWarningMessage(`Forget ${item.brick.name}?`, { modal: true, detail: 'Wi-Fi will work again after the next connection with the cable or Bluetooth.' }, 'Forget')) await ev3(['forget', item.brick.serial]);
    });
    command('ev3.bluetooth', async () => {
        if (process.platform === 'win32') await vscode.env.openExternal(vscode.Uri.parse('ms-settings:bluetooth'));
        vscode.window.showInformationMessage('Pair the brick in the Bluetooth settings of this computer and confirm it on the brick. It has to be done only once, a network (PAN) is not needed.');
    });
    const serialOf = item => item?.brick?.serial || current()?.serial;
    const on = item => { const s = serialOf(item); if (!s) throw new Error('No brick is connected.'); return ['--brick', s]; };
    const nameOf = item => state.bricks.find(b => b.serial === serialOf(item))?.name;
    const power = async (item, word, text) => {
        const brick = on(item);
        if (await vscode.window.showWarningMessage(`${text} ${nameOf(item)}?`, { modal: true, detail: 'A running program is stopped.' }, text) === text) await ev3([word, ...brick]);
    };
    command('ev3.reboot', item => power(item, 'reboot', 'Restart'));
    command('ev3.off', item => power(item, 'off', 'Switch off'));
    command('ev3.ssh', item => terminal('EV3 SSH', ['ssh', ...on(item)]));
    command('ev3.rename', async item => {
        const brick = on(item);
        const name = await vscode.window.showInputBox({ title: 'Name of the brick', value: nameOf(item), validateInput: v => /^[A-Za-z0-9]([A-Za-z0-9-]{0,30}[A-Za-z0-9])?$/.test(v) ? undefined : 'Use only letters, digits and dashes.' });
        if (name) await ev3(['rename', ...brick, name]);
    });
    command('ev3.update', async item => {
        const brick = on(item);
        const project = vscode.workspace.getConfiguration('ev3').get('updates');
        const pick = await vscode.window.showQuickPick([
            { label: '$(cloud-download) Look for a new version', id: 'net', description: project },
            { label: '$(file-zip) Install a file', id: 'file', description: '.ev3update' },
            { label: '$(gear) Where are the updates?', id: 'source', description: project || 'a project on GitHub' }], { title: 'Update of the brick' });
        if (pick?.id === 'net') await lookForUpdate(context, state.bricks.find(b => b.serial === brick[1]), false);
        if (pick?.id === 'source') await vscode.commands.executeCommand('workbench.action.openSettings', 'ev3.updates');
        if (pick?.id === 'file') {
            const file = await vscode.window.showOpenDialog({ filters: { 'Update of Bricked OS': ['ev3update'] }, title: 'Update of the brick' });
            if (file && await vscode.window.showWarningMessage(`Install ${path.basename(file[0].fsPath)} on ${nameOf(item)}?`, { modal: true, detail: UPDATE_NOTE }, 'Install')) await update([file[0].fsPath, ...brick]);
        }
    });
    command('ev3.java', async item => {
        const brick = on(item);
        const answer = await vscode.window.showInformationMessage(`Install Java on ${nameOf(item)}?`, { modal: true, detail: 'OpenJDK 8 from Azul (free, license GPL-2.0 with the Classpath exception) is downloaded, 115 MB, and copied to the brick. It takes several minutes, do not turn the brick off.' }, 'Install', 'I have a file');
        if (!answer) return;
        const file = answer === 'Install' ? [] : await vscode.window.showOpenDialog({ title: 'Java for the brick', filters: { 'Archive with Java': ['gz', 'tgz', 'zip'] } });
        if (!file) return;
        const last = await steps(`Installing Java on ${nameOf(item)}`, 'the brick prepares Java, it takes several minutes', ['java', '--json', ...brick, ...file.map(f => f.fsPath)]);
        vscode.window.showInformationMessage(`EV3: ${last.already ? 'the brick has Java already' : 'Java is installed'}: ${last.version}`);
    });
    command('ev3.refresh', () => files.refresh());
    command('ev3.attach', () => openTerminal('attach', 'EV3: running program', ['attach']));
    command('ev3.files.start', i => openTerminal(`ev3:/${i.path}`, `EV3: ${i.label}`, ['start', i.path]));
    command('ev3.files.download', async i => {
        const near = vscode.workspace.workspaceFolders?.[0].uri.fsPath || os.homedir();
        if (i.contextValue === 'folder') {
            const to = await vscode.window.showOpenDialog({ canSelectFolders: true, canSelectFiles: false, openLabel: 'Download here', defaultUri: vscode.Uri.file(near) });
            if (to) await vscode.window.withProgress({ location: vscode.ProgressLocation.Window, title: `EV3: downloading ${i.label}` }, () => ev3(['get', i.path, path.join(to[0].fsPath, i.label)]));
            return;
        }
        const to = await vscode.window.showSaveDialog({ defaultUri: vscode.Uri.file(path.join(near, i.label)) });
        if (to) await ev3(['get', i.path, to.fsPath]);
    });
    command('ev3.files.delete', async i => {
        if (await vscode.window.showWarningMessage(`Delete ${i.path} from the brick?`, { modal: true, detail: i.contextValue === 'folder' ? 'The program is deleted with everything that it has written.' : undefined }, 'Delete')) { await ev3(['rm', i.path]); files.refresh(); }
    });
    command('ev3.files.rename', async i => {
        const name = await vscode.window.showInputBox({ value: i.label, title: 'New name' });
        if (name) { await ev3(['mv', i.path, path.posix.join(path.posix.dirname(i.path), name)]); files.refresh(); }
    });
    command('ev3.files.mount', () => vscode.workspace.updateWorkspaceFolders(vscode.workspace.workspaceFolders?.length || 0, 0, { uri: vscode.Uri.parse('ev3:/'), name: `EV3: ${current()?.name || 'brick'}` }));

    context.subscriptions.push(
        vscode.window.registerWebviewViewProvider('ev3.brick', {
            resolveWebviewView: v => showBrick(context, v.webview, () => v.visible, f => v.onDidChangeVisibility(f), f => v.onDidDispose(f)),
        }),
        output, bar, bricksView, filesView, problems, { dispose: stopStatus }, { dispose: () => bricks.stop?.() },
        vscode.workspace.registerFileSystemProvider('ev3', new BrickFiles(files), { isCaseSensitive: true }),
        vscode.debug.registerDebugConfigurationProvider('ev3', debugProvider),
        vscode.debug.registerDebugAdapterDescriptorFactory('ev3', debugAdapter),
        vscode.debug.registerDebugAdapterTrackerFactory('ev3', debugTracker),
        finished.event(() => files.refresh()),
        vscode.debug.onDidTerminateDebugSession(s => { if (s.type === 'ev3') files.refresh(); }),
        vscode.workspace.onDidChangeConfiguration(e => { if (e.affectsConfiguration('ev3.python')) python = undefined; }));
    return { ev3, status: () => state, onChange: changed.event }; // for tests and other extensions
}

module.exports = { activate, deactivate() { } };
