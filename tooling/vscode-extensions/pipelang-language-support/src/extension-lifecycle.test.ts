// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert = require("assert");
import { loader } from "./test-support";
import type { ExtensionContext } from "vscode";
import type { Settings } from "./analysis";
import os = require("os");
import path = require("path");
import { pathToFileURL } from "url";

type Callback = (...args: unknown[]) => void;
type Uri = ReturnType<typeof fileUri>;

class Watcher {
  disposed = false;
  change!: (uri: Uri) => void;

  constructor(readonly pattern: unknown) {}

  onDidCreate() {}
  onDidDelete() {}

  onDidChange(callback: (uri: Uri) => void) {
    this.change = callback;
  }

  dispose() {
    this.disposed = true;
  }
}

interface SentMessage {
  method: string;
  params: {
    textDocument?: { uri: string; text?: string; version: number };
    contentChanges?: object[];
    changes?: object[];
  };
}

const callbacks = new Map<string, Callback[]>();
interface TestProviders {
  registerHoverProvider: {
    provideHover(...args: unknown[]): Promise<{ arguments: (MarkdownString & { isTrusted?: boolean })[] }>;
  };
  registerSignatureHelpProvider: {
    provideSignatureHelp(...args: unknown[]): Promise<{
      activeParameter: number;
      signatures: { arguments: MarkdownString[]; parameters: { arguments: MarkdownString[] }[] }[];
    }>;
  };
  registerRenameProvider: { provideRenameEdits(...args: unknown[]): Promise<unknown> };
  registerCodeActionsProvider: {
    provideCodeActions(...args: unknown[]): Promise<{ command: { command: string; arguments: unknown[] } }[]>;
  };
}

const providers = new Map<PropertyKey, unknown>();

function registered<K extends keyof TestProviders>(name: K): TestProviders[K] {
  assert(providers.has(name), name);
  return providers.get(name) as TestProviders[K];
}

const clients: FakeClient[] = [];
const commands = new Map<string, Callback>();
const watchers: Watcher[] = [];
const firstRoot = path.join(os.tmpdir(), "pipelang-extension-first");
const secondRoot = path.join(os.tmpdir(), "pipelang-extension-second");
const fileUri = (fileName: string) => ({ scheme: "file", toString: () => pathToFileURL(fileName).href });
const disposable = () => ({ dispose() {} });
const event = (name: string) => (callback: Callback) => {
  const existing = callbacks.get(name) || [];
  callbacks.set(name, [...existing, callback]);
  return disposable();
};
const emit = (name: string, ...arguments_: unknown[]) => callbacks.get(name)!.forEach((callback) => callback(...arguments_));
class Value {
  readonly arguments: unknown[];
  constructor(...values: unknown[]) {
    this.arguments = values;
  }
}
class MarkdownString {
  language?: string;
  constructor(public value = "") {}

  appendCodeblock(value: string, language: string) {
    this.value = value;
    this.language = language;
  }

  appendMarkdown(value: string) { this.value += value; }
}
class FakeClient {
  readonly notifications: SentMessage[] = [];
  readonly ready: Promise<void>;
  disposed = false;
  writeBackpressured = false;
  finishStartup!: () => void;
  finishDrain!: () => void;

  constructor(readonly settings: Settings,
    readonly receive: (method: string, params: object) => void,
    readonly reportError: (error: Error, terminal: boolean) => void) {
    this.ready = (settings.sourceRoots[0] === secondRoot)
      ? new Promise<void>((resolve) => { this.finishStartup = resolve; }) : Promise.resolve();
    clients.push(this);
  }

  notify(method: string, params: SentMessage["params"]) {
    this.notifications.push({ method, params });
    return true;
  }

  async waitForWritable() {
    if (this.writeBackpressured)
      await new Promise<void>((resolve) => { this.finishDrain = resolve; });
  }
  async request(_method: string, _params: { range?: object }): Promise<unknown> { return null; }
  dispose(): void | Promise<void> { this.disposed = true; }
}
const fileName = path.join(firstRoot, "Unsaved.pipe");
const uri = fileUri(fileName);
const document = { languageId: "pipelang", uri, fileName, version: 1, getText: () => "var value = 2;" };
const otherFile = path.join(secondRoot, "Other.pipe");
const otherUri = fileUri(otherFile);
const otherDocument = { ...document, uri: otherUri, fileName: otherFile };
const vscode = {
  Position: Value, Range: Value, Hover: Value, Location: Value, Diagnostic: Value, DiagnosticRelatedInformation: Value,
  RelativePattern: Value,
  CodeAction: Value, CodeActionKind: { RefactorRewrite: "refactor.rewrite" },
  SemanticTokensLegend: Value, SemanticTokens: Value, InlayHint: Value, FoldingRange: Value, DocumentSymbol: Value,
  SymbolInformation: Value, CompletionItem: Value, TextEdit: Value,
  SignatureHelp: Value, SignatureInformation: Value, ParameterInformation: Value,
  MarkdownString, CompletionItemKind: { Variable: 6, Keyword: 14 }, InlayHintKind: { Type: 1 },
  SymbolKind: { Method: 6, Field: 8, Variable: 13 }, DiagnosticSeverity: { Error: 0, Warning: 1 },
  Uri: { parse: (value: string) => value, file: (value: string) => value },
  commands: { registerCommand: (name: string, callback: Callback) => { commands.set(name, callback); return disposable(); } },
  window: { createOutputChannel: () => ({ appendLine() {}, dispose() {} }) },
  workspace: {
    isTrusted: false,
    textDocuments: [document],
    createFileSystemWatcher: (pattern: unknown) => {
      const watcher = new Watcher(pattern);
      watchers.push(watcher);
      return watcher;
    },
    getConfiguration: (_section: string, resource: Uri) => ({ get: (key: string, fallback: unknown) =>
      key === "sourceRoots" && resource ? (resource === otherUri ? [secondRoot] : [firstRoot, secondRoot]) : fallback }),
    getWorkspaceFolder: (resource: Uri) => ({ uri: fileUri(resource === otherUri ? secondRoot : firstRoot) }),
    onDidOpenTextDocument: event("open"), onDidChangeTextDocument: event("change"),
    onDidCloseTextDocument: event("close"), onDidSaveTextDocument: event("save"),
    onDidChangeConfiguration: event("configuration"), onDidGrantWorkspaceTrust: event("trust")
  },
  languages: new Proxy({ createDiagnosticCollection: () => ({ set() {}, delete() {}, clear() {}, dispose() {} }) }, {
    get(target, name) {
      return Reflect.get(target, name) || ((_selector: unknown, provider: unknown) => {
        providers.set(name, provider || _selector);
        return disposable();
      });
    }
  })
};
const originalLoad = loader._load;
loader._load = function load(name, parent, isMain) {
  if (name === "vscode") return vscode;
  if (name === "./language-client") return { LanguageClient: FakeClient };
  return originalLoad.call(this, name, parent, isMain);
};
const extension = require("./extension") as typeof import("./extension");
loader._load = originalLoad;
// activate loads its client lazily, so scope the stub to activation too.
(async () => {
  loader._load = function load(name, parent, isMain) {
    if (name === "./language-client") return { LanguageClient: FakeClient };
    return originalLoad.call(this, name, parent, isMain);
  };
  const context = { subscriptions: [] } as Pick<ExtensionContext, "subscriptions">;
  try {
    extension.activate(context as ExtensionContext);
  } finally {
    loader._load = originalLoad;
  }
  await new Promise(setImmediate);
  assert.strictEqual(clients.length, 0, "Untrusted workspace spawned a compiler client");
  vscode.workspace.isTrusted = true;
  emit("trust");
  await new Promise(setImmediate);
  assert.strictEqual(clients.length, 1);
  const client = clients[0];
  assert.deepStrictEqual(client.settings.sourceRoots, [firstRoot, secondRoot]);
  assert(client.notifications.some((item) => item.method === "textDocument/didOpen" && item.params.textDocument!.text === document.getText()));
  const provider = registered("registerHoverProvider");
  let finish!: (value: unknown) => void;
  client.request = () => new Promise((resolve) => { finish = resolve; });
  const hover = provider.provideHover(document, { line: 0, character: 1 }, { isCancellationRequested: false });
  await new Promise(setImmediate);
  ++document.version;
  const change = { range: { start: { line: 0, character: 12 }, end: { line: 0, character: 13 } }, text: "3" };
  emit("change", { document, contentChanges: [change] });
  finish({ contents: { value: "int var" }, range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } });
  assert.strictEqual(await hover, null, "Client published a stale version hover");
  const transmitted = client.notifications.find((item) => item.method === "textDocument/didChange");
  assert.deepStrictEqual(transmitted!.params.contentChanges, [change]);
  assert.strictEqual(transmitted!.params.textDocument!.version, 2);
  client.request = async () => ({ contents: { value: "Result<List<int>,string> var" }, range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } });
  const typedHover = await provider.provideHover(document, { line: 0, character: 1 }, { isCancellationRequested: false });
  assert.strictEqual(typedHover.arguments[0].value, "Result<List<int>,string> var");
  assert.strictEqual(typedHover.arguments[0].language, "pipelang");
  client.request = async () => ({
    contents: { kind: "markdown", value: "**Returns** — A result" },
    range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } }
  });
  const documentedHover = await provider.provideHover(document, { line: 0, character: 1 });
  assert.strictEqual(documentedHover.arguments[0].value, "**Returns** — A result");
  assert.strictEqual(documentedHover.arguments[0].isTrusted, undefined);

  client.request = async () => ({
    activeSignature: 0, activeParameter: 1, signatures: [{
      label: "int Utility.Add(int left, int right)",
      documentation: { kind: "markdown", value: "Adds two values" },
      parameters: [
        { label: "int left" },
        { label: "int right", documentation: { kind: "markdown", value: "The addend" } }
      ]
    }]
  });
  const signatureProvider = registered("registerSignatureHelpProvider");
  const signature = await signatureProvider.provideSignatureHelp(document, { line: 0, character: 1 });
  assert.strictEqual(signature.activeParameter, 1);
  assert.strictEqual(signature.signatures[0].arguments[1].value, "Adds two values");
  assert.strictEqual(signature.signatures[0].parameters[1].arguments[1].value, "The addend");
  ++document.version;
  document.getText = () => "x".repeat(1024 * 1024 + 1);
  emit("change", { document, contentChanges: [] });
  assert.strictEqual(client.notifications.at(-1)!.method, "textDocument/didClose");
  assert.strictEqual(await provider.provideHover(document, { line: 0, character: 1 }), null);
  emit("save", document);
  assert.strictEqual(client.notifications.at(-1)!.method, "workspace/didChangeWatchedFiles");
  ++document.version;
  document.getText = () => "var value = 3;";
  emit("change", { document, contentChanges: [] });
  assert.strictEqual(client.notifications.at(-1)!.method, "textDocument/didOpen");
  assert.strictEqual(client.notifications.at(-1)!.params.textDocument!.text, document.getText());
  const lastFullVersion = document.version;
  ++document.version;
  emit("change", { document, contentChanges: [change] });
  client.receive("pipelang/documentResyncRequired", { uri: document.uri.toString(), version: lastFullVersion });
  client.request = async () => null;
  await provider.provideHover(document, { line: 0, character: 1 });
  assert.strictEqual(client.notifications.at(-1)!.method, "textDocument/didOpen");
  assert.strictEqual(client.notifications.at(-1)!.params.textDocument!.version, document.version);

  client.writeBackpressured = true;
  const beforeBurst = client.notifications.length;
  for (let i = 0; i < 3; ++i) {
    ++document.version;
    emit("change", { document, contentChanges: [change] });
  }
  const dependency = fileUri(path.join(firstRoot, "Closed.pipe"));
  watchers[0].change(dependency);
  assert.strictEqual(client.notifications.length, beforeBurst);
  client.writeBackpressured = false;
  client.finishDrain();
  await new Promise(setImmediate);
  assert.deepStrictEqual(client.notifications.slice(beforeBurst).map((message) => message.method),
    ["textDocument/didChange", "workspace/didChangeWatchedFiles"]);
  assert.strictEqual(client.notifications[beforeBurst].params.textDocument!.version, document.version);
  assert.deepStrictEqual(client.notifications[beforeBurst].params.contentChanges, [{ text: document.getText() }]);
  assert.deepStrictEqual(client.notifications.at(-1)!.params.changes, [{ uri: dependency.toString(), type: 2 }]);

  client.receive("pipelang/documentResyncRequired", {
    uri: document.uri.toString(), version: document.version - 1, reopen: true
  });
  await provider.provideHover(document, { line: 0, character: 1 });
  assert.strictEqual(client.notifications.at(-1)!.method, "textDocument/didOpen");
  assert.strictEqual(client.notifications.at(-1)!.params.textDocument!.version, document.version);

  vscode.workspace.textDocuments.push(otherDocument);
  emit("open", otherDocument);
  const otherClient = clients[1];
  assert.deepStrictEqual(otherClient.settings.sourceRoots, [secondRoot]);
  otherClient.request = () => assert.fail("A stale position was sent after initialization");
  const startupHover = provider.provideHover(otherDocument, { line: 0, character: 1 });
  ++otherDocument.version;
  emit("change", { document: otherDocument, contentChanges: [] });
  otherClient.finishStartup();
  assert.strictEqual(await startupHover, null);
  assert.strictEqual(otherClient.notifications.at(-1)!.params.textDocument!.version, otherDocument.version);
  emit("save", otherDocument);
  assert.strictEqual(otherClient.notifications.at(-1)!.method, "textDocument/didSave");
  assert.strictEqual(client.notifications.at(-1)!.method, "workspace/didChangeWatchedFiles");

  const peerFile = pathToFileURL(path.join(firstRoot, "A+B.pipe")).href;
  const peerUri = { scheme: "file", toString: () => peerFile.replace("+", "%2B") };
  const peer = { ...document, uri: peerUri, version: 1 };
  vscode.workspace.textDocuments.push(peer);
  emit("open", peer);
  client.request = () => new Promise((resolve) => { finish = resolve; });
  const renameProvider = registered("registerRenameProvider");
  const staleRename = renameProvider.provideRenameEdits(document, { line: 0, character: 4 }, "renamed");
  await new Promise(setImmediate);
  ++peer.version;
  const target = { uri: peerFile, version: 1 };
  finish({ documentChanges: [{ textDocument: target, edits: [] }] });
  assert.strictEqual(await staleRename, null);
  client.request = async () => ({ documentChanges: [{ textDocument: { ...target, version: null }, edits: [] }] });
  assert.strictEqual(await renameProvider.provideRenameEdits(document, { line: 0, character: 4 }, "renamed"), null);
  const codeActions = registered("registerCodeActionsProvider");
  const codeActionEdit = { documentChanges: [{ textDocument: { uri: document.uri.toString(), version: document.version }, edits: [] }] };
  client.request = async () => [{ title: "Use explicit type", edit: codeActionEdit }];
  const [action] = await codeActions.provideCodeActions(document, change.range);
  client.request = async (method, params) => {
    assert.strictEqual(method, "textDocument/codeAction");
    assert.deepStrictEqual(params.range, change.range);
    return [];
  };
  assert.strictEqual(await commands.get(action.command.command)!(...action.command.arguments), false);
  ++document.version;
  assert.strictEqual(await commands.get(action.command.command)!(...action.command.arguments), false);

  client.reportError(new Error("Language server exited"), true);
  assert(client.disposed);
  emit("change", { document, contentChanges: [] });
  assert.strictEqual(clients.length, 2);
  await new Promise((resolve) => setTimeout(resolve, 1050));
  await provider.provideHover(document, { line: 0, character: 1 });
  assert.strictEqual(clients.length, 3);
  const reconnected = clients[2].notifications.filter((item) => item.method === "textDocument/didOpen");
  assert.deepStrictEqual(reconnected.map((item) => item.params.textDocument!.uri),
    [document.uri.toString(), peerUri.toString()]);

  let finishClose!: () => void;
  clients[2].dispose = () => {
    clients[2].disposed = true;
    return new Promise<void>((resolve) => { finishClose = resolve; });
  };
  const settingsChanged = { affectsConfiguration: () => true };
  const originalConfiguration = vscode.workspace.getConfiguration;
  let timeoutMs = 2000;
  vscode.workspace.getConfiguration = (section, resource) => {
    const original = originalConfiguration(section, resource);
    return {
      get(key: string, fallback: unknown) {
        if (key === "diagnostics.timeoutMs")
          return timeoutMs;
        return original.get(key, fallback);
      }
    };
  };
  emit("configuration", settingsChanged);
  timeoutMs = 3000;
  emit("configuration", settingsChanged);
  ++document.version;
  emit("change", { document, contentChanges: [] });
  emit("close", peer);
  const pendingHover = provider.provideHover(document, { line: 0, character: 1 });
  await new Promise(setImmediate);
  assert.strictEqual(clients.length, 4, "Only the independent folder can restart");
  assert.deepStrictEqual(clients[3].settings.sourceRoots, [secondRoot]);
  finishClose();
  await pendingHover;
  assert.strictEqual(clients.length, 5, "Repeated restarts must coalesce");
  assert.strictEqual(clients[4].settings.timeoutMs, 3000);
  const reopened = clients[4].notifications.filter((item) => item.method === "textDocument/didOpen");
  assert.strictEqual(reopened.length, 1);
  assert.strictEqual(reopened[0].params.textDocument!.uri, uri.toString());
  assert.strictEqual(reopened[0].params.textDocument!.version, document.version);

  for (const subscription of context.subscriptions) subscription.dispose();
  assert(clients[2].disposed);
  assert(otherClient.disposed);
  assert(watchers.every((watcher) => watcher.disposed));
  console.log("PipeLang extension trust, lifecycle, incremental forwarding, stale hover and literal type presentation passed");
})().catch((error) => { console.error(error); process.exitCode = 1; });
