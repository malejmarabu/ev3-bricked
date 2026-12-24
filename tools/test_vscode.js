// Runs the extension without VS Code: a brick connects, disappears while everything is shown and comes back.
// usage: node test_vscode.js <ev3.pyz> <pid of ev3link> <command that starts ev3link again>
'use strict';
const Module = require('module'), path = require('path'), fs = require('fs'), os = require('os'), cp = require('child_process');

const [tool, pid, again] = process.argv.slice(2);
let fails = 0;
const check = (ok, text, detail) => { console.log(`${ok ? 'ok   ' : 'FAIL '} ${text}${ok ? '' : `: ${JSON.stringify(detail)}`}`); if (!ok) fails++; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async f => { for (let i = 0; i < 300 && !f(); i++) await sleep(100); return f(); };

class Emitter { constructor() { this.all = new Set(); this.event = f => { this.all.add(f); return { dispose: () => this.all.delete(f) }; }; } fire(v) { this.all.forEach(f => f(v)); } }
const terminals = [], shown = [], errors = [], messages = [], commands = {}, trees = {}, settings = {}, configured = new Emitter();
let view, receive;
const quiet = () => new Proxy(function () { }, { get: (t, k) => k === Symbol.toPrimitive ? () => '' : k === 'then' ? undefined : quiet(), apply: () => quiet(), construct: () => quiet() });
const show = (...a) => { shown.push(a[0]); return Promise.resolve(); };
const vscode = {
    EventEmitter: Emitter,
    TreeItem: class { constructor(label) { this.label = label; } }, ThemeIcon: class { }, ThemeColor: class { },
    TreeItemCollapsibleState: {}, StatusBarAlignment: {}, ViewColumn: {}, FileType: {}, FileChangeType: {}, FileSystemError: {},
    Uri: Object.assign(class { constructor(p) { this.fsPath = p; } }, { joinPath: (b, ...p) => ({ fsPath: path.join(b.fsPath, ...p) }), from: x => x, parse: x => x, file: x => ({ fsPath: x }) }),
    window: new Proxy({
        createOutputChannel: () => ({ appendLine() { }, append() { }, show() { }, clear() { } }),
        createTreeView: (id, o) => { trees[id] = o.treeDataProvider; return { visible: true, onDidChangeVisibility: () => ({}) }; },
        createStatusBarItem: () => vscode.bar = { show() { } },
        createTerminal: o => { terminals.push(o); o.pty.onDidWrite(t => o.text = (o.text || '') + t); o.pty.open(); return { show() { } }; },
        registerWebviewViewProvider: (_, p) => { view = p; return {}; },
        showErrorMessage: show, showWarningMessage: show, showInformationMessage: show,
    }, { get: (t, k) => t[k] ?? quiet() }),
    workspace: new Proxy({ getConfiguration: () => ({ get: k => settings[k] }), onDidChangeConfiguration: configured.event }, { get: (t, k) => t[k] ?? quiet() }),
    commands: { registerCommand: (id, f) => { commands[id] = f; return {}; }, executeCommand() { } },
    languages: { createDiagnosticCollection: quiet }, debug: quiet(), env: quiet(), ProgressLocation: {},
};
const load = Module._load;
Module._load = (name, ...a) => name === 'vscode' ? vscode : load(name, ...a);
process.on('uncaughtException', e => errors.push(e.stack));
process.on('unhandledRejection', e => errors.push(String(e && e.stack)));

(async () => {
    const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'ev3-vscode-'));
    fs.cpSync(path.join(__dirname, 'vscode'), folder, { recursive: true });
    fs.copyFileSync(tool, path.join(folder, 'ev3.pyz'));
    const context = { extensionPath: folder, extensionUri: { fsPath: folder }, subscriptions: [], globalState: { get() { }, update() { } } };
    const api = require(path.join(folder, 'extension.js')).activate(context);
    view.resolveWebviewView({
        visible: true, onDidChangeVisibility: () => ({}), onDidDispose: () => ({}),
        webview: { postMessage: m => messages.push(m), onDidReceiveMessage: f => { receive = f; } },
    });
    receive({ ready: true });
    const connected = () => api.status().bricks.some(b => b.current);
    check(await until(connected), 'the brick connects', api.status());
    check(await until(() => messages.some(m => m.state?.battery)), 'motors, sensors and battery', messages);
    check(await until(() => messages.some(m => m.screen)), 'the display', messages.length);

    const set = on => { settings['show.display'] = on; configured.fire({ affectsConfiguration: s => s === 'ev3.show' }); return messages.length; };
    let from = set(false);
    await sleep(1500);
    check(messages.slice(from - 1).some(m => m.state) && !messages.slice(from + 1).some(m => m.screen), 'a hidden display is not read', messages.slice(from).map(m => Object.keys(m)));
    check(messages.findLast(m => m.parts).parts.display === false, 'the panel hides the display');
    from = set(true);
    check(await until(() => messages.slice(from).some(m => m.screen)), 'it is back when it is shown again', messages.slice(from));
    const tree = trees['ev3.bricks'];
    const rows = () => tree.getChildren().flatMap(b => tree.getChildren(b));
    check(await until(() => rows().length > 1), 'the tree with the brick', rows());

    // the terminal of a program
    const program = path.join(folder, 'ask.py');
    fs.writeFileSync(program, "print('name:', end=' ', flush=True)\nn = input()\nprint('hello', n)\nopen('out.txt', 'w').write(n)\nraise SystemExit(3)\n");
    settings.data = 'always';
    const uri = new vscode.Uri(program);
    commands['ev3.run'](uri);
    check(await until(() => terminals[0]?.text?.includes('name: ')), 'a program starts in a terminal', terminals[0]?.text);
    for (const c of 'Evx\x7fa\r') terminals[0].pty.handleInput(c);
    check(await until(() => terminals[0].text.includes('(3)')) && terminals[0].text.includes('hello Eva\r\n'), 'it gets a line, a letter can be deleted', terminals[0].text);
    const data = path.join(folder, 'ev3-data', 'out.txt');
    check(await until(() => fs.existsSync(data) && fs.readFileSync(data, 'utf8') === 'Eva'), 'its data are downloaded');
    check(await until(() => terminals[0].text.includes('starts it again')), 'it can be started again');
    terminals[0].text = '';
    terminals[0].pty.handleInput('\r');
    check(await until(() => terminals[0].text.includes('name: ')), 'Enter starts it again', terminals[0].text);
    commands['ev3.attach']();
    check(await until(() => terminals[1]?.text?.includes('name: ')), 'another terminal shows the running program', terminals[1]?.text);
    terminals[1].pty.handleInput('\x03');
    check(await until(() => terminals[1].pty.over), 'Ctrl+C stops it', terminals[1].text);
    check(await until(() => !api.status().bricks.some(b => !b.connected)), 'only bricks that are connected are shown');

    process.kill(Number(pid), 'SIGKILL');
    receive({ key: 'enter', time: 80 });
    trees['ev3.files'].getChildren();
    check(await until(() => !connected()), 'the brick is gone', api.status());
    rows();
    receive({ key: 'enter', time: 80 });
    await sleep(6000);
    check(messages.at(-1).off, 'the panel says that no brick is connected', messages.at(-1));
    check(!messages.some(m => m.state?.error || m.screen?.error), 'no error is taken for a state');
    check(vscode.bar.text.includes('debug-disconnect'), 'the status bar as well', vscode.bar.text);

    const link = cp.spawn('sh', ['-c', `exec ${again}`], { stdio: 'ignore' });
    const before = messages.length;
    check(await until(() => connected() && messages.slice(before).some(m => m.state?.battery)), 'it connects again by itself', api.status());
    link.kill();
    check(!shown.length && !errors.length, 'no message and no error', { shown, errors });
    context.subscriptions.forEach(s => s?.dispose?.());
    fs.rmSync(folder, { recursive: true });
    console.log(`RESULT ${fails} failures`);
    process.exit(fails ? 1 : 0);
})();
