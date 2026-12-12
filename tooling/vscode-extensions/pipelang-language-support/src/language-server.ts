// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Standard LSP over stdio. All semantic information comes from the compiler.
import type * as M from "./analysis";
import type * as L from "vscode-languageserver-types";
import type { Envelope, Request, RequestId, Notification } from "./messages";
import path = require("path");
import { fileURLToPath, pathToFileURL } from "url";
import { MessageReader, writeMessage, MAX_DOCUMENT_BYTES } from "./protocol";
import { compile, normalizeAnalysis, formatDocument } from "./compiler-service";
import { readSourceBytes } from "./source-project";

import features = require("./semantic-features");
import navigation = require("./semantic-navigation");

const MAX_OPEN_BYTES = 16 * 1024 * 1024;
const MAX_DOCUMENTS = 64;
const MAX_PENDING_REQUESTS = 64;
const MAX_DISCOVERY_RETRIES = 3;
const DOCUMENT_LIMIT_MESSAGE = "PipeLang document exceeds the compiler/editor resource limit (1 MiB per document, 16 MiB total, 64 open documents).";

function compare(left: L.Position, right: L.Position) {
  return left.line - right.line || left.character - right.character;
}

function contains(value: L.Range, point: L.Position) {
  return value && compare(value.start, point) <= 0 && compare(point, value.end) < 0;
}

function hasSemanticErrors(result: M.Analysis | null) {
  return !result || (result.semanticDiagnostics || result.diagnostics).some((item) => item.severity !== 2);
}


function settingsFrom(value: Partial<M.Settings> = {}): M.Settings {
  value = value ?? {};
  return {
    executablePath: typeof value.executablePath === "string" && value.executablePath && !value.executablePath.includes("\0")
      ? value.executablePath : (process.platform === "win32" ? "pipelang-modelc.exe" : "pipelang-modelc"),
    timeoutMs: typeof value.timeoutMs === "number" && Number.isSafeInteger(value.timeoutMs) && value.timeoutMs >= 100 && value.timeoutMs <= 60000 ? value.timeoutMs : 10000,
    sourceRoots: Array.isArray(value.sourceRoots) ? value.sourceRoots.filter((root) => typeof root === "string") : [],
    maxOutputBytes: typeof value.maxOutputBytes === "number" && Number.isSafeInteger(value.maxOutputBytes) && value.maxOutputBytes >= 1024 && value.maxOutputBytes <= 4194304
      ? value.maxOutputBytes : 4194304
  };
}

interface OpenDocument extends M.Source, L.VersionedTextDocumentIdentifier {
  timer?: NodeJS.Timeout;
  controller?: AbortController;
  overlays: M.Source[];
  result?: M.Analysis;
  analysis?: Promise<M.Analysis | null>;
  discoveryRetries?: number;
}

interface Pending {
  uri?: string;
  controller?: AbortController;
}

interface Work {
  signal: AbortSignal;
  run(): Promise<void>;
  resolve(value: null): void;
  cancel(): void;
}

type Analyze = (document: OpenDocument, settings: M.Settings, signal: AbortSignal) => Promise<M.Analysis>;

/** Manage versioned snapshots and serialize compiler work for one connection. */
class LanguageServer {
  readonly documents = new Map<string, OpenDocument>();
  readonly desynchronized = new Map<string, number>();
  readonly pending = new Map<RequestId, Pending>();
  analysisWaiters = 0;
  private settings = settingsFrom();
  private initialized = false;
  shutdown = false;
  readonly queued = new Map<string | Pending, Work>();
  private active = false;
  private revision = 0;

  constructor(private readonly send: (message: Envelope) => void,
    private readonly analyze: Analyze = compile) {}

  respond(id: RequestId | undefined, result: unknown) {
    this.send({ jsonrpc: "2.0", id, result });
  }

  error(id: RequestId | undefined, code: number, message: string) {
    this.send({ jsonrpc: "2.0", id, error: { code, message } });
  }

  notify(...[method, params]: Notification) {
    this.send({ jsonrpc: "2.0", method, params });
  }

  /** Queue work behind the active compiler. Cancellation resolves the queued work as null. */
  scheduleAnalysis(document: OpenDocument,
    signal: AbortSignal,
    operation?: undefined,
    key?: Pending): Promise<M.Analysis | null>;
  scheduleAnalysis(document: OpenDocument,
    signal: AbortSignal,
    operation: (signal: AbortSignal) => Promise<L.TextEdit[]>,
    key?: Pending): Promise<L.TextEdit[] | null>;
  scheduleAnalysis(document: OpenDocument,
    signal: AbortSignal,
    operation?: (signal: AbortSignal) => Promise<L.TextEdit[]>,
    key: string | Pending = document.uri): Promise<M.Analysis | L.TextEdit[] | null> {
    return new Promise((resolve, reject) => {
      if (signal.aborted) {
        resolve(null);
        return;
      }

      const work: Work = {
        signal,
        resolve,
        run: async () => {
          try {
            resolve(operation ? await operation(signal) : await this.analyze(document, this.settings, signal));
          } catch (error) {
            reject(error);
          }
        },
        cancel: () => {
          if (this.queued.get(key) === work) {
            this.queued.delete(key);
            resolve(null);
          }
        }
      };
      signal.addEventListener("abort", work.cancel, { once: true });
      this.queued.set(key, work);
      this.runNext();
    });
  }

  private runNext() {
    if (this.active || this.queued.size === 0)
      return;

    const [uri, work] = this.queued.entries().next().value!;
    this.queued.delete(uri);
    work.signal.removeEventListener("abort", work.cancel);
    if (work.signal.aborted) {
      work.resolve(null);
      this.runNext();
      return;
    }

    // One compiler process per server keeps aggregate CPU/memory bounded.
    this.active = true;
    Promise.resolve().then(work.run).finally(() => {
      this.active = false;
      this.runNext();
    });
  }

  private retire(document: OpenDocument) {
    clearTimeout(document.timer);
    document.controller?.abort();
    delete document.discoveryRetries;
    const queued = this.queued.get(document.uri);
    if (queued) {
      this.queued.delete(document.uri);
      queued.signal.removeEventListener("abort", queued.cancel);
      queued.resolve(null);
    }
    for (const [id, request] of this.pending) {
      if (request.uri === document.uri) {
        this.pending.delete(id);
        request.controller?.abort();
        this.error(id, -32801, "Document changed during the request");
      }
    }
  }

  private update(item: L.VersionedTextDocumentIdentifier,
    text: string | undefined,
    { retry = false, rejectionMessage = DOCUMENT_LIMIT_MESSAGE } = {}) {
    const previous = this.documents.get(item.uri);
    const knownVersion = previous?.version ?? this.desynchronized.get(item.uri);
    const outOfOrder = knownVersion !== undefined && (item.version < knownVersion ||
      (item.version === knownVersion && (previous || !retry)));
    if (!Number.isSafeInteger(item.version) || outOfOrder)
      return;

    ++this.revision;
    // Any project fragment can affect another open document. Abort its typed snapshot too.
    for (const open of this.documents.values()) {
      this.retire(open);
      delete open.analysis;
      delete open.result;
      this.notify("textDocument/publishDiagnostics", { uri: open.uri, version: open.version, diagnostics: [] });
      if (open !== previous)
        this.scheduleDiagnostics(open);
    }

    this.documents.delete(item.uri);
    if (typeof text !== "string" || Buffer.byteLength(text, "utf8") > MAX_DOCUMENT_BYTES || this.documents.size >= MAX_DOCUMENTS || [...this.documents.values()].reduce((sum, item) => sum + Buffer.byteLength(item.text, "utf8"), 0) + Buffer.byteLength(text || "", "utf8") > MAX_OPEN_BYTES) {
      const canRetryChange = this.desynchronized.size < MAX_DOCUMENTS || this.desynchronized.has(item.uri);
      if (canRetryChange)
        this.desynchronized.set(item.uri, item.version);
      this.notify("textDocument/publishDiagnostics", { uri: item.uri, version: item.version, diagnostics: [] });
      this.notify("pipelang/documentResyncRequired", { uri: item.uri, version: item.version, reopen: !canRetryChange });
      this.notify("window/logMessage", { type: 1, message: rejectionMessage });
      return;
    }

    let fileName;
    try {
      fileName = fileURLToPath(item.uri);
    } catch {
      return;
    }

    const document: OpenDocument = { uri: item.uri, fileName, text, version: item.version, overlays: [] };
    this.desynchronized.delete(item.uri);
    this.documents.set(item.uri, document);
    this.scheduleDiagnostics(document);
  }

  private scheduleDiagnostics(document: OpenDocument) {
    clearTimeout(document.timer);
    document.timer = setTimeout(() => { void this.analysis(document); }, 150);
  }

  private projectDiagnostics(document: OpenDocument, result: M.Analysis) {
    const fileName = path.normalize(document.fileName);
    const own = result.diagnostics.filter((item) => path.normalize(item.file || "") === fileName);
    if (own.length || !hasSemanticErrors(result))
      return own;

    const openFiles = new Set([...this.documents.values()].map((item) => path.normalize(item.fileName)));
    const dependency = (result.semanticDiagnostics || result.diagnostics).find((item) =>
      item.severity !== 2 && item.file && !openFiles.has(path.normalize(item.file)));
    if (!dependency?.file)
      return own;

    const start = { line: 0, character: 0 };
    return [{ code: dependency.code, severity: dependency.severity, source: dependency.source,
      message: `Checked dependency ${path.basename(dependency.file)}: ${dependency.message}`,
      range: { start, end: start }, relatedInformation: [{ message: dependency.message,
        location: { uri: pathToFileURL(dependency.file).href, range: dependency.range } }] }];
  }

  analysis(document: OpenDocument) {
    if (document.analysis)
      return document.analysis;

    clearTimeout(document.timer);
    document.controller = new AbortController();
    const controller = document.controller;
    document.overlays = [...this.documents.values()].map(({ fileName, text }) => ({ fileName, text }));
    const attempt = this.scheduleAnalysis(document, controller.signal).then((result) => {
      if (!result || this.documents.get(document.uri) !== document || controller.signal.aborted)
        return null;

      const diagnostics = this.projectDiagnostics(document, result);
      this.notify("textDocument/publishDiagnostics", { uri: document.uri, version: document.version, diagnostics: diagnostics.map(({ file, ...item }) => item) });
      document.result = result;
      return result;
    }).catch((error) => {
      if (this.documents.get(document.uri) !== document || controller.signal.aborted)
        return null;

      if (document.analysis === attempt)
        delete document.analysis;
      const retries = document.discoveryRetries || 0;
      if (error.discoverySettled && retries < MAX_DISCOVERY_RETRIES) {
        document.discoveryRetries = retries + 1;
        void error.discoverySettled.then(() => {
          if (this.documents.get(document.uri) === document && !controller.signal.aborted && !document.analysis)
            this.scheduleDiagnostics(document);
        });
      }
      this.notify("textDocument/publishDiagnostics", { uri: document.uri, version: document.version, diagnostics: [] });
      this.notify("window/logMessage", { type: 1, message: `PipeLang analysis unavailable: ${error.message}` });
      return null;
    });
    document.analysis = attempt;
    return attempt;
  }

  private async awaitAnalysis(document: OpenDocument) {
    ++this.analysisWaiters;
    try {
      return await this.analysis(document);
    } finally {
      --this.analysisWaiters;
    }
  }

  private async format(message: Request & { id: RequestId }) {
    const { id, params = {} } = message;
    const uri = params.textDocument?.uri ?? "";
    const document = this.documents.get(uri);
    if (!document) {
      this.respond(id, []);
      return;
    }
    if (this.pending.size >= MAX_PENDING_REQUESTS) {
      this.error(id, -32000, "PipeLang pending request limit exceeded");
      return;
    }

    const controller = new AbortController();
    const request = { uri, controller };
    this.pending.set(id, request);
    try {
      const edits = await this.scheduleAnalysis(document, controller.signal,
        (signal) => formatDocument(document, this.settings, signal, params.options || {}, params.range), request);
      if (this.pending.get(id) !== request || this.documents.get(uri) !== document)
        return;

      this.respond(id, edits);
      this.pending.delete(id);
    } catch (error) {
      if (this.pending.get(id) !== request)
        return;
      this.pending.delete(id);
      this.error(id, -32803, error instanceof Error ? error.message : String(error));
    }
  }

  private async query(message: Request & { id: RequestId }) {
    const { id, method, params = {} } = message;
    let uri = params?.textDocument?.uri || params?.item?.data?.analysisUri || params?.item?.uri || "";
    let document = this.documents.get(uri);
    if (!document && !params?.item?.data?.analysisUri && params?.item?.data?.id) {
      document = [...this.documents.values()].find((item) => item.result?.methods?.some((method) => method.id === params.item?.data.id));
      if (document)
        uri = document.uri;
    }
    if (!document) {
      this.respond(id, method === "textDocument/completion" ? [] : null);
      return;
    }

    if (this.pending.size >= MAX_PENDING_REQUESTS || this.analysisWaiters >= MAX_PENDING_REQUESTS) {
      this.error(id, -32000, "PipeLang pending request limit exceeded");
      return;
    }

    const request: Pending = { uri };
    this.pending.set(id, request);
    const result = await this.awaitAnalysis(document);
    if (this.pending.get(id) !== request)
      return;

    this.pending.delete(id);
    if (!result || this.documents.get(uri) !== document) {
      this.respond(id, method === "textDocument/completion" ? [] : null);
      return;
    }

    if (method === "callHierarchy/incomingCalls" || method === "callHierarchy/outgoingCalls") {
      this.respond(id, navigation.callHierarchy(result, params.item!, method === "callHierarchy/incomingCalls", uri));
      return;
    }

    if (method === "textDocument/codeAction") {
      const actions = [];
      const inferred = new Map<string, M.CheckedSymbol[]>();
      for (const symbol of result.symbols) {
        if (symbol.kind !== "inferred-type" || symbol.range.file !== document.fileName)
          continue;
        if (params.range && (compare(symbol.range.end, params.range.start) < 0 || compare(symbol.range.start, params.range.end) > 0))
          continue;

        const key = JSON.stringify(symbol.range);
        if (!inferred.has(key))
          inferred.set(key, []);
        inferred.get(key)!.push(symbol);
      }
      if (inferred.size !== 1) {
        this.respond(id, []);
        return;
      }
      for (const matches of inferred.values()) {
        const types = [...new Set(matches.map((item) => item.type))];
        if (types.length !== 1)
          continue;

        const symbol = matches[0];
        const editRange = { start: symbol.range.start, end: symbol.range.end };
        const text = features.applyChanges(document.text, [{ range: editRange, text: types[0] }]);
        const candidate = { ...document, uri: uri + "#explicit-" + id, text,
          overlays: document.overlays.map((item) => item.fileName === document.fileName ? { ...item, text } : item) };
        this.pending.set(id, request);
        request.controller = new AbortController();
        const cancel = () => request.controller?.abort();
        document.controller!.signal.addEventListener("abort", cancel, { once: true });
        let checked;
        try {
          checked = await this.scheduleAnalysis(candidate, request.controller.signal, undefined, request);
        } finally {
          document.controller!.signal.removeEventListener("abort", cancel);
        }
        if (this.pending.get(id) !== request)
          return;
        this.pending.delete(id);
        if (hasSemanticErrors(checked))
          continue;

        actions.push({ title: "Use explicit inferred type '" + types[0] + "'", kind: "refactor.rewrite", edit: {
          documentChanges: [{ textDocument: { uri, version: document.version }, edits: [{ range: editRange, newText: types[0] }] }]
        } });
      }
      this.respond(id, actions);
      return;
    }

    if (method === "textDocument/documentSymbol") {
      this.respond(id, features.documentSymbols(result, document.fileName));
      return;
    }
    if (method === "textDocument/semanticTokens/full") {
      this.respond(id, features.semanticTokens(result, document.fileName));
      return;
    }
    if (method === "textDocument/inlayHint") {
      this.respond(id, features.inlayHints(result, document.fileName, params.range));
      return;
    }
    if (method === "textDocument/foldingRange") {
      this.respond(id, features.foldingRanges(result, document.fileName));
      return;
    }

    const point = params.position;
    if (!point || !Number.isSafeInteger(point.line) || !Number.isSafeInteger(point.character)) {
      this.error(id, -32602, "A document position is required");
      return;
    }

    if (method === "textDocument/typeDefinition") {
      this.respond(id, navigation.typeDefinition(result, document.fileName, point));
      return;
    }
    if (method === "textDocument/implementation") {
      this.respond(id, navigation.implementation(result, document.fileName, point));
      return;
    }
    if (method === "textDocument/signatureHelp") {
      this.respond(id, navigation.signatureHelp(result, document.fileName, point));
      return;
    }
    if (method === "textDocument/prepareCallHierarchy") {
      this.respond(id, navigation.prepareCallHierarchy(result, document.fileName, point, uri));
      return;
    }

    if (method === "textDocument/references") {
      this.respond(id, features.references(result, document.fileName, point, params.context?.includeDeclaration === true));
      return;
    }
    if (method === "textDocument/prepareRename") {
      this.respond(id, features.prepareRename(result, document.fileName, point));
      return;
    }
    if (method === "textDocument/rename") {
      const edit = features.rename(result, document.fileName, point, params.newName ?? "", this.documents);
      if (!edit) {
        this.respond(id, null);
        return;
      }

      // Recheck the complete proposed source through modelc before returning edits.
      // This rejects reserved identifiers, capture and changes in overload binding.
      const originals = new Map((result.sources || document.overlays).map((item) => [item.fileName, item.text]));
      const prospective = new Map(originals);
      for (const change of edit.documentChanges) {
        const fileName = fileURLToPath(change.textDocument.uri);
        const original = prospective.get(fileName);
        if (original === undefined)
          throw new Error("Rename source is outside the checked compiler closure");

        const changes = [...change.edits].sort((left, right) => compare(right.range.start, left.range.start));
        prospective.set(fileName, features.applyChanges(original, changes.map((item) => ({ range: item.range, text: item.newText }))));
      }
      const text = prospective.get(document.fileName)!;
      const candidate = { ...document, uri: uri + "#rename-" + id, text,
        overlays: [...prospective].map(([fileName, source]) => ({ fileName, text: source })) };
      this.pending.set(id, request);
      request.controller = new AbortController();
      const cancel = () => request.controller?.abort();
      const documentSignal = document.controller!.signal;
      documentSignal.addEventListener("abort", cancel, { once: true });
      let validEdit;
      let sourcesMatch = true;
      try {
        const checked = await this.scheduleAnalysis(candidate, request.controller.signal, undefined, request);
        validEdit = !hasSemanticErrors(checked);
        if (validEdit) {
          const openFiles = new Set([...this.documents.values()].map((item) => path.normalize(item.fileName)));
          for (const [fileName, source] of originals) {
            if (openFiles.has(path.normalize(fileName)))
              continue;

            const original = Buffer.from(source, "utf8");
            const current = await readSourceBytes(fileName, original.length, request.controller.signal).catch(() => null);
            if (!current?.equals(original)) {
              sourcesMatch = false;
              break;
            }
          }
        }
      } catch (error) {
        if (this.pending.get(id) !== request)
          return;

        throw error;
      } finally {
        documentSignal.removeEventListener("abort", cancel);
      }
      if (this.pending.get(id) !== request)
        return;

      this.pending.delete(id);
      if (!validEdit) {
        this.error(id, -32803, "Compiler rejected the proposed rename");
        return;
      }
      if (!sourcesMatch) {
        this.error(id, -32801, "A rename target changed on disk");
        return;
      }
      this.respond(id, edit);
      return;
    }

    const symbols = result.symbols.filter((item) => !item.range?.file || path.normalize(item.range.file) === path.normalize(document.fileName));
    if (method === "textDocument/completion") {
      const unique = new Map<string, L.CompletionItem>();
      for (const symbol of symbols) {
        if (!symbol.isDeclaration || (symbol.scope && !contains(symbol.scope, point)))
          continue;
        if (symbol.kind === "variable" && compare(symbol.range.start, point) > 0)
          continue;

        unique.set(symbol.name, { label: symbol.name, detail: symbol.type, kind: symbol.kind === "method" ? 2 : symbol.kind === "class" ? 7 : 6 });
      }
      this.respond(id, [...unique.values()]);
      return;
    }

    const matches = symbols.filter((item) => contains(item.range, point));
    const symbol = matches[0];
    if (method === "textDocument/definition" || method === "textDocument/declaration") {
      const call = result.calls?.find((item) => item.range.file === document.fileName && contains(item.range, point));
      const target = navigation.documentationDefinition(result, document.fileName, point) ||
        symbol?.definition || call?.definition?.range;
      this.respond(id, target ? { uri: pathToFileURL(target.file || document.fileName).toString(), range: { start: target.start, end: target.end } } : null);
      return;
    }

    this.respond(id, navigation.hover(result, document.fileName, point));
  }

  private async workspaceSymbols(id: RequestId, query: string) {
    if (this.pending.size >= MAX_PENDING_REQUESTS || this.analysisWaiters >= MAX_PENDING_REQUESTS) {
      this.error(id, -32000, "PipeLang pending request limit exceeded");
      return;
    }

    const request = {};
    const revision = this.revision;
    this.pending.set(id, request);
    const symbols = new Map<string, L.SymbolInformation>();
    for (const document of this.documents.values()) {
      const result = await this.awaitAnalysis(document);
      if (this.pending.get(id) !== request)
        return;
      if (!result)
        continue;

      for (const symbol of features.declarations(result)) {
        if (!symbol.isDeclaration || !symbol.name.toLocaleLowerCase().includes(query.toLocaleLowerCase()))
          continue;
        if (!["method", "field", "Class", "Record", "Enum", "Interface"].includes(symbol.kind))
          continue;

        const value: L.SymbolInformation = { name: symbol.name, kind: features.symbolKind(symbol.kind),
          location: { uri: pathToFileURL(symbol.range.file).toString(), range: { start: symbol.range.start, end: symbol.range.end } } };
        symbols.set(JSON.stringify(value), value);
      }
    }
    this.pending.delete(id);
    if (revision !== this.revision) {
      this.error(id, -32801, "Workspace changed during symbol search");
      return;
    }
    this.respond(id, [...symbols.values()]);
  }

  /** Dispatch one decoded JSON-RPC message and reject stale document work on edits. */
  handle(message: Request) {
    const { id, method, params = {} } = message;
    if (method === "initialize") {
      if (this.initialized) {
        this.error(id, -32600, "Server is already initialized");
        return;
      }

      this.settings = settingsFrom(params?.initializationOptions);
      this.initialized = true;
      this.respond(id, { capabilities: { positionEncoding: "utf-16", textDocumentSync: { openClose: true, change: 2, save: { includeText: false } },
        hoverProvider: true, definitionProvider: true, declarationProvider: true, typeDefinitionProvider: true, implementationProvider: true,
        signatureHelpProvider: { triggerCharacters: ["(", ","] }, callHierarchyProvider: true,
        referencesProvider: true, renameProvider: { prepareProvider: true }, documentSymbolProvider: true,
        workspaceSymbolProvider: true, semanticTokensProvider: { legend: { tokenTypes: features.TOKEN_TYPES, tokenModifiers: features.TOKEN_MODIFIERS }, full: true },
        inlayHintProvider: true, foldingRangeProvider: true, documentFormattingProvider: true, documentRangeFormattingProvider: true,
        codeActionProvider: { codeActionKinds: ["refactor.rewrite"] }, completionProvider: { resolveProvider: false } },
        serverInfo: { name: "PipeLang compiler language server", version: "0.0.1" } });
      return;
    }

    if (!this.initialized || this.shutdown) {
      if (id !== undefined)
        this.error(id, -32002, "Server is not initialized or has shut down");
      return;
    }

    switch (method) {
      case "initialized": break;
      case "workspace/didChangeConfiguration": {
        const changes = params?.settings?.pipelang || params?.settings || {};
        this.settings = settingsFrom({ ...this.settings, ...changes });
        ++this.revision;
        for (const document of this.documents.values()) {
          this.retire(document);
          delete document.analysis;
          delete document.result;
          this.notify("textDocument/publishDiagnostics", { uri: document.uri, version: document.version, diagnostics: [] });
          this.scheduleDiagnostics(document);
        }
        break;
      }
      case "shutdown":
        this.dispose();
        this.shutdown = true;
        this.respond(id, null);
        break;
      case "$/cancelRequest": {
        if (params.id === undefined)
          break;

        const request = this.pending.get(params.id);
        if (request) {
          this.pending.delete(params.id);
          request.controller?.abort();
          this.error(params.id, -32800, "Request cancelled");
        }
        break;
      }
      case "textDocument/didOpen":
      case "textDocument/didChange": {
        const item = params.textDocument;
        if (!item || typeof item.version !== "number")
          break;

        const identifier = { uri: item.uri, version: item.version };
        if (method === "textDocument/didOpen") {
          this.update(identifier, item.text, { retry: true });
          break;
        }

        const document = this.documents.get(item.uri);
        const changes = params.contentChanges || [];
        if (!document) {
          if (this.desynchronized.has(item.uri) && changes.length === 1 &&
            !changes[0].range && typeof changes[0].text === "string")
            this.update(identifier, changes[0].text);
          break;
        }

        try {
          this.update(identifier, features.applyChanges(document.text, changes));
        } catch (error) {
          this.update(identifier, undefined, { rejectionMessage: error instanceof Error ? error.message : String(error) });
        }
        break;
      }
      case "textDocument/didSave":
      case "workspace/didChangeWatchedFiles":
        ++this.revision;
        for (const document of this.documents.values()) {
          this.retire(document);
          delete document.analysis;
          this.scheduleDiagnostics(document);
        }
        break;
      case "textDocument/didClose": {
        if (!params.textDocument)
          break;

        ++this.revision;
        const document = this.documents.get(params.textDocument.uri);
        if (document)
          this.retire(document);
        this.documents.delete(params.textDocument.uri);
        this.desynchronized.delete(params.textDocument.uri);
        for (const open of this.documents.values()) {
          this.retire(open);
          delete open.analysis;
          this.scheduleDiagnostics(open);
        }
        this.notify("textDocument/publishDiagnostics", { uri: params.textDocument.uri, diagnostics: [] });
        break;
      }
      case "textDocument/formatting":
      case "textDocument/rangeFormatting":
        if (id !== undefined)
          void this.format({ ...message, id });
        break;
      case "workspace/symbol":
        if (id !== undefined) void this.workspaceSymbols(id, String(params?.query || "")).catch((error) => { this.pending.delete(id); this.error(id, -32603, error.message); });
        break;
      case "textDocument/typeDefinition":
      case "textDocument/implementation":
      case "textDocument/signatureHelp":
      case "textDocument/prepareCallHierarchy":
      case "callHierarchy/incomingCalls":
      case "callHierarchy/outgoingCalls":
      case "textDocument/codeAction":
      case "textDocument/documentSymbol":
      case "textDocument/references":
      case "textDocument/prepareRename":
      case "textDocument/rename":
      case "textDocument/declaration":
      case "textDocument/semanticTokens/full":
      case "textDocument/inlayHint":
      case "textDocument/foldingRange":
      case "textDocument/hover":
      case "textDocument/definition":
      case "textDocument/completion":
        if (id !== undefined) void this.query({ ...message, id }).catch((error) => { this.pending.delete(id); this.error(id, -32603, error.message); });
        break;
      default:
        if (id !== undefined)
          this.error(id, -32601, `Unsupported LSP method: ${method}`);
    }
  }

  /** Cancel outstanding work and release all document snapshots. */
  dispose() {
    for (const document of this.documents.values())
      this.retire(document);
    this.documents.clear();
    this.desynchronized.clear();
  }
}

if (require.main === module) {
  const server = new LanguageServer((message) => writeMessage(process.stdout, message));
  const reader = new MessageReader<Request>((message) => {
    if (message.method === "exit") {
      server.dispose();
      process.exit(server.shutdown ? 0 : 1);
    }
    try {
      server.handle(message);
    } catch (error) {
      if (message.id !== undefined)
        server.error(message.id, -32602, error instanceof Error ? error.message : String(error));
    }
  }, (error) => {
    process.stderr.write(`PipeLang LSP transport: ${error.message}\n`);
    server.dispose();
    process.exitCode = 1;
    process.stdin.destroy();
  });
  process.stdin.on("data", (chunk) => reader.push(chunk));
  process.stdin.on("end", () => server.dispose());
  process.stdout.on("error", () => { server.dispose(); process.stdin.destroy(); });
}

export { LanguageServer, compile, settingsFrom, normalizeAnalysis, contains };
