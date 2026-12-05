// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const assert = require("assert");
const Module = require("module");
const callbacks = new Map();
const providers = new Map();
const clients = [];
const disposable = () => ({ dispose() {} });
const event = (name) => (callback) => { callbacks.set(name, callback); return disposable(); };
class Value {
  constructor(...arguments_) { this.arguments = arguments_; }
}
class MarkdownString {
  constructor(value = "") { this.value = value; }
  appendCodeblock(value, language) { this.value = value; this.language = language; }
  appendMarkdown(value) { this.value += value; }
}
class FakeClient {
  constructor(settings) {
    this.settings = settings;
    this.ready = Promise.resolve();
    this.notifications = [];
    clients.push(this);
  }
  notify(method, params) { this.notifications.push({ method, params }); }
  async request() { return null; }
  dispose() { this.disposed = true; }
}
const uri = { scheme: "file", toString: () => "file:///tmp/Unsaved.pipe" };
const document = { languageId: "pipelang", uri, fileName: "/tmp/Unsaved.pipe", version: 1, getText: () => "var value = 2;" };
const vscode = {
  Position: Value, Range: Value, Hover: Value, Location: Value, Diagnostic: Value, DiagnosticRelatedInformation: Value,
  CodeAction: Value, CodeActionKind: { RefactorRewrite: "refactor.rewrite" },
  SemanticTokensLegend: Value, SemanticTokens: Value, InlayHint: Value, FoldingRange: Value, DocumentSymbol: Value,
  SymbolInformation: Value, CompletionItem: Value, TextEdit: Value,
  SignatureHelp: Value, SignatureInformation: Value, ParameterInformation: Value,
  MarkdownString, CompletionItemKind: { Variable: 6, Keyword: 14 }, InlayHintKind: { Type: 1 },
  SymbolKind: { Method: 6, Field: 8, Variable: 13 }, DiagnosticSeverity: { Error: 0, Warning: 1 },
  Uri: { parse: (value) => value, file: (value) => value },
  window: { createOutputChannel: () => ({ appendLine() {}, dispose() {} }) },
  workspace: {
    isTrusted: false,
    textDocuments: [document],
    getConfiguration: () => ({ get: (key, fallback) => key === "modelCompilerPath" ? "selected-modelc" : fallback }),
    onDidOpenTextDocument: event("open"), onDidChangeTextDocument: event("change"),
    onDidCloseTextDocument: event("close"), onDidSaveTextDocument: event("save"),
    onDidChangeConfiguration: event("configuration"), onDidGrantWorkspaceTrust: event("trust")
  },
  languages: new Proxy({ createDiagnosticCollection: () => ({ set() {}, delete() {}, clear() {}, dispose() {} }) }, {
    get(target, name) {
      return target[name] || ((_selector, provider) => {
        providers.set(name, provider || _selector);
        return disposable();
      });
    }
  })
};
const originalLoad = Module._load;
Module._load = function load(name, parent, isMain) {
  if (name === "vscode") return vscode;
  if (name === "./language-client") return { LanguageClient: FakeClient };
  return originalLoad.call(this, name, parent, isMain);
};
const extension = require("./extension");
Module._load = originalLoad;
// activate loads its client lazily, so scope the stub to activation too.
(async () => {
  Module._load = function load(name, parent, isMain) {
    if (name === "./language-client") return { LanguageClient: FakeClient };
    return originalLoad.call(this, name, parent, isMain);
  };
  const context = { subscriptions: [] };
  try {
    extension.activate(context);
  } finally {
    Module._load = originalLoad;
  }
  await new Promise(setImmediate);
  assert.strictEqual(clients.length, 0, "Untrusted workspace spawned a compiler client");
  vscode.workspace.isTrusted = true;
  callbacks.get("trust")();
  await new Promise(setImmediate);
  assert.strictEqual(clients.length, 1);
  const client = clients[0];
  assert(client.notifications.some((item) => item.method === "textDocument/didOpen" && item.params.textDocument.text === document.getText()));
  const provider = providers.get("registerHoverProvider");
  let finish;
  client.request = () => new Promise((resolve) => { finish = resolve; });
  const hover = provider.provideHover(document, { line: 0, character: 1 }, { isCancellationRequested: false });
  await new Promise(setImmediate);
  ++document.version;
  const change = { range: { start: { line: 0, character: 12 }, end: { line: 0, character: 13 } }, text: "3" };
  callbacks.get("change")({ document, contentChanges: [change] });
  finish({ contents: { value: "int var" }, range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } });
  assert.strictEqual(await hover, null, "Client published a stale version hover");
  const transmitted = client.notifications.find((item) => item.method === "textDocument/didChange");
  assert.deepStrictEqual(transmitted.params.contentChanges, [change]);
  assert.strictEqual(transmitted.params.textDocument.version, 2);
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
  const signatureProvider = providers.get("registerSignatureHelpProvider");
  const signature = await signatureProvider.provideSignatureHelp(document, { line: 0, character: 1 });
  assert.strictEqual(signature.activeParameter, 1);
  assert.strictEqual(signature.signatures[0].arguments[1].value, "Adds two values");
  assert.strictEqual(signature.signatures[0].parameters[1].arguments[1].value, "The addend");
  for (const subscription of context.subscriptions) subscription.dispose();
  assert(client.disposed);
  console.log("PipeLang extension trust, lifecycle, incremental forwarding, stale hover and literal type presentation passed");
})().catch((error) => { console.error(error); process.exitCode = 1; });
