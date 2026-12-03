// Engine999 VS Code extension: script API completion / hover read from the installed engine's Ruby services,
// and the "engine999" debugger that connects to the Engine999 editor's DAP server (F5 Run, F9 breakpoints).
// Each running editor writes %LOCALAPPDATA%\Engine999\editors\<pid>.json { pid, port, project, studio, guide }.
'use strict';
const vscode = require('vscode');
const fs = require('fs');
const path = require('path');
const os = require('os');

// Script variable -> Ruby class in Assets/Studio (Worker.rb, GameServices.rb, Gameplay.rb).
const SERVICES = {
  graphics: 'StudioGraphics', physics: 'StudioPhysics', input: 'StudioInput', camera: 'StudioCamera', scene: 'StudioScene',
  debug: 'StudioDebug', state: 'StudioState', audio: 'StudioAudio', ui: 'StudioUi', animation: 'StudioAnimation',
  skeletal: 'StudioSkeletal', gameplay: 'StudioGameplay', net: 'StudioNet', sequencer: 'StudioSequencer', entity: 'StudioEntity',
  nav: 'StudioNav', fluid: 'StudioFluid', cloth: 'StudioCloth'
};
const CHAINS = { gamepad: 'StudioGamepad', find: 'StudioEntity', entity_by_id: 'StudioEntity', character: 'StudioCharacter', spawn: 'StudioSpawn' };
// Engine plumbing the scripts never call.
const INTERNAL = new Set(['initialize', 'method_missing', 'respond_to_missing?', 'assign', 'validate', 'validate_bool', 'commands', 'changes', 'drain',
  'profile', 'levels', 'events', 'end_frame', 'font_update', 'input_tick', 'navigate', 'shown_color', 'text_assign', 'gamepad_assign', 'put', 'to_s', 'inspect']);
const FILES = ['Worker.rb', 'GameServices.rb', 'Gameplay.rb'];

function localAppData() { return process.env.LOCALAPPDATA || path.join(os.homedir(), 'AppData', 'Local'); }
function alive(pid) { try { process.kill(pid, 0); return true; } catch (e) { return e.code === 'EPERM'; } }
function normal(p) { return path.resolve(p).toLowerCase(); }

// Running Engine999 editors (stale files of closed editors are skipped).
function editors() {
  const folder = path.join(localAppData(), 'Engine999', 'editors');
  let names = [];
  try { names = fs.readdirSync(folder).filter(n => n.endsWith('.json')); } catch { return []; }
  const result = [];
  for (const name of names) {
    try {
      const info = JSON.parse(fs.readFileSync(path.join(folder, name), 'utf8'));
      if (info && info.port && info.pid && alive(info.pid)) result.push(info);
    } catch { /* being rewritten */ }
  }
  return result;
}
function inside(file, root) { const f = normal(file), r = normal(root); return f === r || f.startsWith(r.endsWith(path.sep) ? r : r + path.sep); }
// The editor whose project contains the file / workspace folder; a single running editor is used as is.
function editorFor(fsPath) {
  const all = editors();
  const candidates = [];
  if (fsPath) candidates.push(fsPath);
  const active = vscode.window.activeTextEditor;
  if (active && active.document.uri.scheme === 'file') candidates.push(active.document.uri.fsPath);
  for (const folder of vscode.workspace.workspaceFolders || []) candidates.push(folder.uri.fsPath);
  for (const file of candidates) {
    let best = null;
    for (const info of all) if (info.project && inside(file, info.project) && (!best || info.project.length > best.project.length)) best = info;
    if (best) return best;
  }
  return all.length === 1 ? all[0] : null;
}

// ---------------------------------------------------------------- API index
function parseArgs(line, start) {
  // Balanced (...) after the method name, or the rest of the line up to ';' for `def name a, b`.
  if (line[start] === '(') {
    let depth = 0;
    for (let i = start; i < line.length; ++i) {
      if (line[i] === '(') ++depth;
      else if (line[i] === ')' && --depth === 0) return line.slice(start + 1, i).trim();
    }
    return line.slice(start + 1).trim();
  }
  const rest = line.slice(start).split(';')[0].trim();
  return rest;
}
function indexFolder(studio) {
  const classes = {};
  for (const file of FILES) {
    let text;
    try { text = fs.readFileSync(path.join(studio, file), 'utf8'); } catch { continue; }
    let current = null, comments = [];
    for (const raw of text.split(/\r?\n/)) {
      const line = raw.trim();
      const owner = /^(?:class|module)\s+([A-Z]\w*)/.exec(line);
      if (owner) { current = owner[1]; classes[current] = classes[current] || {}; comments = []; continue; }
      if (line.startsWith('#')) { comments.push(line.replace(/^#\s?/, '')); continue; }
      if (!current) { comments = []; continue; }
      const attr = /^attr_(?:reader|accessor)\s+(.*)$/.exec(line);
      if (attr) {
        for (const m of attr[1].matchAll(/:([a-z_]\w*)/g)) if (!classes[current][m[1]]) classes[current][m[1]] = { name: m[1], args: null, doc: '', kind: 'property' };
        comments = []; continue;
      }
      const def = /^def\s+(self\.)?([a-z_]\w*[?!=]?)/.exec(line);
      if (def) {
        let name = def[2];
        const args = parseArgs(line, def[0].length);
        if (name.endsWith('=')) name = name.slice(0, -1);
        // Class methods (def self.x) are engine plumbing, not calls a script makes.
        if (!def[1] && !INTERNAL.has(name) && !name.startsWith('_') && !name.endsWith('!')) {
          const entry = classes[current][name];
          const doc = comments.join('\n');
          if (!entry || (!entry.doc && doc)) classes[current][name] = { name, args: args || null, doc, kind: def[2].endsWith('=') ? 'property' : 'method' };
        }
      }
      comments = [];
    }
  }
  return classes;
}
let index = { studio: null, classes: {} };
function studioFolder(context) {
  const info = editorFor();
  if (info && info.studio) { context.globalState.update('studio', info.studio); context.globalState.update('guide', info.guide); return info.studio; }
  const known = context.globalState.get('studio');
  if (known && fs.existsSync(known)) return known;
  const installed = path.join(process.env.ProgramFiles || 'C:\\Program Files', 'Engine999', 'Assets', 'Studio');
  return fs.existsSync(installed) ? installed : null;
}
function api(context) {
  const studio = studioFolder(context);
  if (studio && studio !== index.studio) index = { studio, classes: indexFolder(studio) };
  return index.classes;
}
function members(classes, name) { return Object.values(classes[name] || {}); }
// What the text before the cursor is a member of: ui. -> StudioUi, input.gamepad(0). -> StudioGamepad, find('Door'). -> StudioEntity.
function receiver(prefix) {
  const call = /([a-z_]\w*)\s*(?:\([^()]*\))?\s*\.\s*([a-z_]\w*[?!]?)?$/.exec(prefix);
  if (!call) return null;
  const word = call[1];
  if (/\(/.test(call[0].split('.')[0])) return CHAINS[word] || null;
  return SERVICES[word] || CHAINS[word] || null;
}
function signature(entry) { return entry.args === null || entry.args === undefined ? entry.name : entry.args === '' ? entry.name : `${entry.name}(${entry.args})`; }
function item(entry, owner) {
  const kind = entry.kind === 'property' ? vscode.CompletionItemKind.Property : vscode.CompletionItemKind.Method;
  const completion = new vscode.CompletionItem(entry.name, kind);
  completion.detail = `${owner ? owner + '#' : ''}${signature(entry)}`;
  if (entry.doc) completion.documentation = new vscode.MarkdownString(entry.doc);
  return completion;
}

function activate(context) {
  const ruby = { language: 'ruby' };
  context.subscriptions.push(vscode.languages.registerCompletionItemProvider(ruby, {
    provideCompletionItems(document, position) {
      const classes = api(context);
      const prefix = document.lineAt(position).text.slice(0, position.character);
      const owner = receiver(prefix);
      if (owner) return members(classes, owner).map(entry => item(entry, owner));
      if (/\.\s*\w*$/.test(prefix)) return undefined;
      const items = [];
      for (const name of Object.keys(SERVICES)) {
        const service = new vscode.CompletionItem(name, vscode.CompletionItemKind.Module);
        service.detail = `Engine999 ${SERVICES[name]}`;
        items.push(service);
      }
      for (const entry of members(classes, 'StudioScriptHelpers')) items.push(item(entry, null));
      for (const entry of members(classes, 'StudioBehaviour')) if (!SERVICES[entry.name]) items.push(item(entry, null));
      return items;
    }
  }, '.'));
  context.subscriptions.push(vscode.languages.registerHoverProvider(ruby, {
    provideHover(document, position) {
      const range = document.getWordRangeAtPosition(position, /[a-z_]\w*[?!]?/);
      if (!range) return undefined;
      const classes = api(context);
      const word = document.getText(range);
      const before = document.lineAt(position).text.slice(0, range.start.character);
      const owner = receiver(before);
      let entry = owner ? (classes[owner] || {})[word] : null, where = owner;
      if (!entry && !owner) {
        if (SERVICES[word]) return new vscode.Hover(new vscode.MarkdownString(`**${word}** — Engine999 \`${SERVICES[word]}\` service`));
        for (const name of ['StudioScriptHelpers', 'StudioBehaviour']) if ((classes[name] || {})[word]) { entry = classes[name][word]; where = null; break; }
      }
      if (!entry) return undefined;
      const text = new vscode.MarkdownString();
      text.appendCodeblock(`${where ? where + '#' : ''}${signature(entry)}`, 'ruby');
      if (entry.doc) text.appendMarkdown(entry.doc);
      return new vscode.Hover(text, range);
    }
  }));

  // Debugger: F5 / Run and Debug connect to the editor that has this project open.
  context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory('engine999', {
    createDebugAdapterDescriptor(session) {
      const folder = session.workspaceFolder ? session.workspaceFolder.uri.fsPath : undefined;
      const info = editorFor(folder);
      if (!info) throw new Error('Engine999 editor is not running for this project. Open the project in Engine999, then press F5 again.');
      return new vscode.DebugAdapterServer(info.port, '127.0.0.1');
    }
  }));
  const provider = {
    provideDebugConfigurations() { return [{ type: 'engine999', request: 'launch', name: 'Engine999: Run scene' }]; },
    resolveDebugConfiguration(folder, config) {
      if (!config.type && !config.request && !config.name) return { type: 'engine999', request: 'launch', name: 'Engine999: Run scene' };
      return config;
    }
  };
  context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider('engine999', provider));
  context.subscriptions.push(vscode.debug.registerDebugConfigurationProvider('engine999', provider, vscode.DebugConfigurationProviderTriggerKind.Dynamic));

  context.subscriptions.push(vscode.commands.registerCommand('engine999.openGuide', async () => {
    const info = editorFor();
    const guide = (info && info.guide) || context.globalState.get('guide');
    if (!guide || !fs.existsSync(guide)) { vscode.window.showWarningMessage('Engine999 script guide not found. Open the project in the Engine999 editor first.'); return; }
    await vscode.commands.executeCommand('markdown.showPreview', vscode.Uri.file(guide));
  }));
  context.subscriptions.push(vscode.commands.registerCommand('engine999.showEditor', () => {
    const info = editorFor();
    if (!info) vscode.window.showInformationMessage('No running Engine999 editor has this project open.');
    else vscode.window.showInformationMessage(`Engine999 ${info.version || ''} editor: ${info.project} (debug port ${info.port})`);
  }));

  // F5 in a project without launch.json: add the Engine999 configuration once (an existing launch.json is never changed).
  for (const folder of vscode.workspace.workspaceFolders || []) {
    const root = folder.uri.fsPath;
    let project = false;
    try { project = fs.readdirSync(root).some(name => name.toLowerCase().endsWith('.e999project')); } catch { /* not readable */ }
    const launch = path.join(root, '.vscode', 'launch.json');
    if (!project || fs.existsSync(launch)) continue;
    try {
      fs.mkdirSync(path.dirname(launch), { recursive: true });
      fs.writeFileSync(launch, JSON.stringify({ version: '0.2.0', configurations: [{ type: 'engine999', request: 'launch', name: 'Engine999: Run scene' }] }, null, 2) + '\n', { flag: 'wx' });
    } catch { /* created meanwhile or read-only */ }
  }
}
function deactivate() {}
module.exports = { activate, deactivate, _test: { indexFolder, receiver, parseArgs, editors, inside } };
