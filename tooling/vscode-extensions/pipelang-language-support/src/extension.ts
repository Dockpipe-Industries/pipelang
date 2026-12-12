// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type * as L from "vscode-languageserver-types";
import type { Settings } from "./analysis";
import type { LanguageClient as Client, Exit } from "./language-client";
import type { Results, QueryOptions, HierarchyItem, WorkspaceEdit } from "./messages";
import vscode = require("vscode");
import childProcess = require("child_process");
import path = require("path");
import { fileIdentity, MAX_DOCUMENT_BYTES } from "./protocol";

interface CompilerPosition {
  line?: number;
  column?: number;
  utf16_column?: number;
}

interface CompilerRange {
  file: string;
  start: CompilerPosition;
  end: CompilerPosition;
}

interface CompilerDiagnostic {
  severity: string;
  code: string;
  category?: string;
  message: string;
  primary: CompilerRange;
  related?: { range: CompilerRange; message: string }[];
}

interface Configuration {
  key: string;
  folder?: string;
  settings: Settings;
}

interface Session extends Configuration {
  client: Client;
  initialization: Promise<void>;
  versions: Map<string, number>;
  fullVersions: Map<string, number>;
  documents: Set<string>;
  openSnapshots: Set<string>;
  pendingCloses: Set<string>;
  pendingSnapshots: Set<string>;
  watchers: vscode.FileSystemWatcher[];
  pendingFileChange?: { uri: string; type: number };
  drain?: Promise<void>;
  started: boolean;
}

const PIPELANG_COMPLETION_KEYWORDS = [
  "public",
  "private",
  "module",
  "import",
  "static",
  "var",
  "void",
  "mutable",
  "async",
  "await",
  "for",
  "while",
  "foreach",
  "in",
  "break",
  "continue",
  "Interface",
  "Class",
  "Struct",
  "Record",
  "Enum",
  "List",
  "Result",
  "Optional",
  "ArithmeticError",
  "IComparable",
  "string",
  "int",
  "bool",
  "float",
  "new",
  "return",
  "if",
  "else",
  "some",
  "none",
  "has_value",
  "value_or",
  "empty_list",
  "list",
  "count",
  "append",
  "find_by",
  "filter_by",
  "filter",
  "contains_casefolded",
  "filter_contains_casefolded",
  "filter_joined_contains_casefolded",
  "sort_by_ordinal",
  "ascending",
  "descending",
  "propagate",
  "match",
  "ok",
  "err",
  "_",
  "trim",
  "true",
  "false"
];

function pipeLangDiagnosticSeverity(severity: string) {
  switch (severity) {
    case "warning": return vscode.DiagnosticSeverity.Warning;
    case "error":
    default: return vscode.DiagnosticSeverity.Error;
  }
}

function pipeLangPosition(position?: CompilerPosition) {
  const line = Math.max(0, Number(position?.line || 1) - 1);
  const column = Math.max(0, Number(position?.utf16_column || position?.column || 1) - 1);
  return new vscode.Position(line, column);
}

function pipeLangRange(range: CompilerRange) {
  return new vscode.Range(pipeLangPosition(range?.start), pipeLangPosition(range?.end));
}

function editorDocumentation(documentation?: L.MarkupContent) {
  return documentation?.kind === "markdown" ? new vscode.MarkdownString(documentation.value) : documentation?.value;
}

function pipeLangEditorDiagnostics(document: { fileName: string }, diagnostics: CompilerDiagnostic[]) {
  const documentPath = path.normalize(document.fileName);
  return diagnostics
    .filter((item) => path.normalize(String(item?.primary?.file || "")) === documentPath)
    .map((item) => {
      const diagnostic = new vscode.Diagnostic(
        pipeLangRange(item.primary),
        String(item.message || "PipeLang diagnostic"),
        pipeLangDiagnosticSeverity(item.severity)
      );
      diagnostic.code = String(item.code || "");
      diagnostic.source = "PipeLang";
      diagnostic.relatedInformation = (Array.isArray(item.related) ? item.related : []).map((related) => new vscode.DiagnosticRelatedInformation(
        new vscode.Location(vscode.Uri.file(String(related.range.file)), pipeLangRange(related.range)),
        String(related.message || "related location")
      ));
      return diagnostic;
    });
}


/** Run the standalone checker with bounded output. Cancellation or invalid output clears feedback. */
function runPipeLangCheck(document: Pick<vscode.TextDocument, "fileName" | "getText">,
  binary: unknown,
  options: { timeoutMs: unknown; maxOutputBytes: unknown; signal?: AbortSignal },
  execute = childProcess.execFile): Promise<CompilerDiagnostic[] | null> {
  return new Promise((resolve) => {
    if (typeof binary !== "string" || !binary || binary.includes("\0")) {
      resolve(null);
      return;
    }
    const timeoutMs = typeof options.timeoutMs === "number" && Number.isSafeInteger(options.timeoutMs) && options.timeoutMs >= 100
      ? options.timeoutMs : 10000;
    const maxOutputBytes = typeof options.maxOutputBytes === "number" && Number.isSafeInteger(options.maxOutputBytes) && options.maxOutputBytes >= 1024
      ? options.maxOutputBytes : 4194304;
    const child = execute(binary,
      ["check", "--in", document.fileName, "--format", "json", "--stdin"],
      { cwd: path.dirname(document.fileName), windowsHide: true, shell: false,
        timeout: timeoutMs, maxBuffer: maxOutputBytes, signal: options.signal },
      (error, stdout) => {
        if (error && (error.killed || error.name === "AbortError" || error.code === "ERR_CHILD_PROCESS_STDIO_MAXBUFFER")) {
          resolve(null);
          return;
        }
        try {
          const payload: { schema: number; diagnostics: CompilerDiagnostic[] } = JSON.parse(stdout);
          resolve(payload && payload.schema === 1 && Array.isArray(payload.diagnostics) ? payload.diagnostics : null);
        } catch {
          resolve(null);
        }
      });
    child.stdin!.on("error", () => {});
    child.stdin!.end(document.getText(), "utf8");
  });
}

function modelSettings(document: vscode.TextDocument): Settings | null {
  const configuration = vscode.workspace.getConfiguration("pipelang", document.uri);
  const executablePath = configuration.get("modelCompilerPath", "");
  const sourceRoots = configuration.get<string[]>("sourceRoots", []);
  if (!executablePath && !(Array.isArray(sourceRoots) && sourceRoots.length > 0))
    return null;

  return {
    executablePath, sourceRoots,
    timeoutMs: configuration.get("diagnostics.timeoutMs", 10000),
    maxOutputBytes: configuration.get("diagnostics.maxOutputBytes", 4194304)
  };
}

function activateModelEditor(context: vscode.ExtensionContext) {
  const { LanguageClient } = require("./language-client") as typeof import("./language-client");
  const diagnostics = vscode.languages.createDiagnosticCollection("pipelang");
  const output = vscode.window.createOutputChannel("PipeLang Language Server");
  const sessions = new Map<string, Session>();
  const stoppingByFolder = new Map<string | undefined, Set<Promise<Exit>>>();
  const retryAfter = new Map<string, number>();
  const documentSessions = new Map<string, Session>();
  const documents = new Map<string, vscode.TextDocument>();
  const selector = { language: "pipelang", scheme: "file" };
  const isSupported = (document: vscode.TextDocument) => document?.languageId === "pipelang" && document.uri.scheme === "file";
  const editorRange = (value: L.Range) => new vscode.Range(value.start.line, value.start.character, value.end.line, value.end.character);
  const symbolKinds: Record<number, vscode.SymbolKind> = {
    5: vscode.SymbolKind.Class,
    6: vscode.SymbolKind.Method,
    8: vscode.SymbolKind.Field,
    10: vscode.SymbolKind.Enum,
    11: vscode.SymbolKind.Interface,
    23: vscode.SymbolKind.Struct
  };
  const editorSymbolKind = (kind: number) => symbolKinds[kind] ?? vscode.SymbolKind.Variable;


  function publish(params: { uri: string; version?: number; diagnostics: L.Diagnostic[] }) {
    const document = documents.get(params.uri);
    if (!document || (params.version !== undefined && document.version !== params.version)) return;

    diagnostics.set(document.uri, params.diagnostics.map((item) => {
      const result = new vscode.Diagnostic(editorRange(item.range), item.message,
        item.severity === 2 ? vscode.DiagnosticSeverity.Warning : vscode.DiagnosticSeverity.Error);
      result.source = "PipeLang";
      result.code = item.code;
      result.relatedInformation = (item.relatedInformation || []).map((related) => new vscode.DiagnosticRelatedInformation(
        new vscode.Location(vscode.Uri.parse(related.location.uri), editorRange(related.location.range)), related.message));
      return result;
    }));
  }

  function closeSnapshot(session: Session, uri: string) {
    session.fullVersions.delete(uri);
    session.versions.delete(uri);
    if (!session.openSnapshots.has(uri))
      return;

    if (session.client.writeBackpressured) {
      session.pendingCloses.add(uri);
      scheduleSynchronization(session);
    } else {
      session.openSnapshots.delete(uri);
      session.client.notify("textDocument/didClose", { textDocument: { uri } });
    }
  }

  function scheduleSynchronization(session: Session) {
    if (session.drain)
      return;

    session.drain = session.client.waitForWritable().then(() => {
      session.drain = undefined;
      if (sessions.get(session.key) !== session)
        return;

      for (const uri of session.pendingCloses) {
        if (session.client.writeBackpressured)
          break;

        session.pendingCloses.delete(uri);
        closeSnapshot(session, uri);
      }
      for (const uri of session.pendingSnapshots) {
        if (session.client.writeBackpressured)
          break;

        session.pendingSnapshots.delete(uri);
        const document = documents.get(uri);
        if (documentSessions.get(uri) === session && document)
          synchronize(session, document);
      }
      if (session.pendingFileChange && !session.client.writeBackpressured) {
        const change = session.pendingFileChange;
        session.pendingFileChange = undefined;
        notifyFileChange(session, change.uri, change.type);
      }
      if (session.pendingCloses.size || session.pendingSnapshots.size || session.pendingFileChange)
        scheduleSynchronization(session);
    }).catch((error) => loseSession(session, error));
  }

  function notifyFileChange(session: Session, uri: string, type: number) {
    const change = { uri, type };
    if (!session.started || session.client.writeBackpressured) {
      // The server invalidates its checked projects for any watched-file event.
      session.pendingFileChange = change;
      if (session.started)
        scheduleSynchronization(session);
      return;
    }
    session.client.notify("workspace/didChangeWatchedFiles", { changes: [change] });
  }

  function synchronize(session: Session,
    document: vscode.TextDocument,
    changes?: readonly vscode.TextDocumentContentChangeEvent[]) {
    if (!session.started)
      return;

    const uri = document.uri.toString();
    const previous = session.versions.get(uri);
    if (previous === document.version)
      return;

    if (session.pendingCloses.has(uri) || session.client.writeBackpressured) {
      session.pendingSnapshots.add(uri);
      scheduleSynchronization(session);
      return;
    }

    const text = document.getText();
    if (Buffer.byteLength(text, "utf8") > MAX_DOCUMENT_BYTES) {
      closeSnapshot(session, uri);
      return;
    }

    const textDocument = { uri, version: document.version };
    if (previous !== undefined) {
      const incremental = changes?.length && document.version === previous + 1;
      const contentChanges = incremental
        ? changes.map((change) => ({
          text: change.text,
          range: { start: { line: change.range.start.line, character: change.range.start.character },
            end: { line: change.range.end.line, character: change.range.end.character } }
        })) : [{ text }];
      if (session.client.notify("textDocument/didChange", { textDocument, contentChanges })) {
        session.versions.set(uri, document.version);
        if (!incremental)
          session.fullVersions.set(uri, document.version);
        return;
      }
      closeSnapshot(session, uri);
    }

    if (session.client.notify("textDocument/didOpen", { textDocument: { ...textDocument, languageId: "pipelang", text } })) {
      session.versions.set(uri, document.version);
      session.fullVersions.set(uri, document.version);
      session.openSnapshots.add(uri);
    }
  }

  function startSession({ key, settings, folder }: Configuration) {
    const client = new LanguageClient(settings, (...[method, params]) => {
      if (sessions.get(key) !== session)
        return;

      if (method === "textDocument/publishDiagnostics" && documentSessions.get(params.uri) === session)
        publish(params);
      if (method === "pipelang/documentResyncRequired") {
        const latestFull = session.fullVersions.get(params.uri);
        if (params.reopen || latestFull === undefined || latestFull <= params.version) {
          session.fullVersions.delete(params.uri);
          session.versions.delete(params.uri);
        }
      }
      if (method === "window/logMessage")
        output.appendLine(params.message);
    }, (error, terminal) => {
      if (terminal)
        loseSession(session, error);
      else
        output.appendLine(error.message);
    });
    const session: Session = {
      key, settings, folder, client,
      initialization: client.ready,
      versions: new Map(),
      fullVersions: new Map(),
      documents: new Set(),
      openSnapshots: new Set(),
      pendingCloses: new Set(),
      pendingSnapshots: new Set(),
      watchers: [],
      started: false
    };
    sessions.set(key, session);
    const roots = Array.isArray(settings.sourceRoots) ? settings.sourceRoots : [];
    for (const root of new Set(roots.filter((root) => typeof root === "string" && path.isAbsolute(root)))) {
      const watcher = vscode.workspace.createFileSystemWatcher(new vscode.RelativePattern(root, "**/*.pipe"));
      watcher.onDidCreate((uri) => notifyFileChange(session, uri.toString(), 1));
      watcher.onDidChange((uri) => notifyFileChange(session, uri.toString(), 2));
      watcher.onDidDelete((uri) => notifyFileChange(session, uri.toString(), 3));
      session.watchers.push(watcher);
    }
    session.initialization = session.client.ready.then(async () => {
      if (sessions.get(key) !== session)
        return;

      session.started = true;
      retryAfter.delete(key);
      for (const uri of session.documents) {
        await session.client.waitForWritable();
        if (sessions.get(key) !== session)
          return;

        const document = documents.get(uri);
        if (documentSessions.get(uri) === session && document)
          synchronize(session, document);
      }
      if (session.pendingFileChange)
        scheduleSynchronization(session);
    }).catch((error) => loseSession(session, error));
    return session;
  }

  function loseSession(session: Session, error: Error) {
    if (sessions.get(session.key) !== session)
      return;

    sessions.delete(session.key);
    retryAfter.set(session.key, Date.now() + 1000);
    for (const uri of session.documents) {
      documentSessions.delete(uri);
      diagnostics.delete(documents.get(uri)!.uri);
    }
    disposeSession(session);
    output.appendLine(error.message);
  }

  function disposeSession(session: Session) {
    for (const watcher of session.watchers)
      watcher.dispose();
    const closed = Promise.resolve(session.client.dispose());
    const stopping = stoppingByFolder.get(session.folder) || new Set<Promise<Exit>>();
    stoppingByFolder.set(session.folder, stopping);
    stopping.add(closed);
    closed.then(() => {
      stopping.delete(closed);
      if (stopping.size)
        return;

      stoppingByFolder.delete(session.folder);
      for (const [uri, document] of documents) {
        if (!documentSessions.has(uri) && modelConfiguration(document)?.folder === session.folder)
          open(document);
      }
    });
  }

  function modelConfiguration(document: vscode.TextDocument) {
    const settings = modelSettings(document);
    if (!settings)
      return null;

    const folder = vscode.workspace.getWorkspaceFolder(document.uri)?.uri.toString();
    return { key: JSON.stringify([folder, settings]), settings, folder };
  }

  function open(document: vscode.TextDocument) {
    if (!isSupported(document) || !vscode.workspace.isTrusted)
      return;

    const configuration = modelConfiguration(document);
    if (!configuration)
      return;

    const { key, folder } = configuration;
    let session = sessions.get(key);
    const uri = document.uri.toString();
    documents.set(uri, document);
    if (!session) {
      if (Date.now() < (retryAfter.get(key) || 0))
        return;

      // A settings change alters the session key. Wait on the stable folder
      // identity and reopen only documents still present when retirement ends.
      const stopping = stoppingByFolder.get(folder);
      if (stopping)
        return stopping;

      session = startSession(configuration);
      for (const [openUri, candidate] of documents) {
        if (modelConfiguration(candidate)?.key === key) {
          documentSessions.set(openUri, session);
          session.documents.add(openUri);
        }
      }
    }
    documentSessions.set(uri, session);
    session.documents.add(uri);
    synchronize(session, document);
  }

  function disposeSessions() {
    for (const session of sessions.values())
      disposeSession(session);
    sessions.clear();
    retryAfter.clear();
    documentSessions.clear();
    documents.clear();
  }

  function restart() {
    disposeSessions();
    diagnostics.clear();
    vscode.workspace.textDocuments.forEach(open);
  }

  async function query<K extends keyof Results>(method: K,
    document: vscode.TextDocument,
    position: vscode.Position | null,
    token?: vscode.CancellationToken,
    parameters: QueryOptions = {}): Promise<Results[K] | null> {
    const uri = document.uri.toString();
    const version = document.version;
    if (!documentSessions.has(uri)) {
      const stopping = open(document);
      if (stopping)
        await Promise.all(stopping);
    }
    const session = documentSessions.get(uri);
    if (!session)
      return null;

    await session.initialization;
    const unchanged = () => documentSessions.get(uri) === session && documents.get(uri) === document &&
      document.version === version && !token?.isCancellationRequested;
    if (!unchanged())
      return null;

    synchronize(session, document);
    while (session.drain && unchanged())
      await session.drain;
    const isCurrent = () => unchanged() && session.versions.get(uri) === version;
    if (!isCurrent())
      return null;

    try {
      const result = await session.client.request(method, { textDocument: { uri },
        position: position ? { line: position.line, character: position.character } : undefined, ...parameters }, token);
      return isCurrent() ? result : null;
    } catch (error) {
      if (error instanceof Error && "code" in error && (error.code === -32800 || error.code === -32801))
        return null;
      throw error;
    }
  }

  context.subscriptions.push(diagnostics, output, { dispose: disposeSessions },
    vscode.workspace.onDidOpenTextDocument(open),
    vscode.workspace.onDidChangeTextDocument(({ document, contentChanges }) => {
      const session = documentSessions.get(document.uri.toString());
      if (!session) {
        open(document);
        return;
      }

      diagnostics.delete(document.uri);
      synchronize(session, document, contentChanges);
    }),
    vscode.workspace.onDidSaveTextDocument((document) => {
      if (!isSupported(document))
        return;

      const uri = document.uri.toString();
      const session = documentSessions.get(uri);
      if (session?.versions.has(uri) && !session.client.writeBackpressured)
        session.client.notify("textDocument/didSave", { textDocument: { uri } });
      else if (session)
        notifyFileChange(session, uri, 2);

      const fileName = fileIdentity(uri);
      for (const dependent of sessions.values()) {
        if (dependent === session || !Array.isArray(dependent.settings.sourceRoots))
          continue;

        const withinRoots = dependent.settings.sourceRoots.some((root) => {
          if (typeof root !== "string" || !path.isAbsolute(root))
            return false;

          const relative = path.relative(root, fileName);
          return relative !== ".." && !relative.startsWith(`..${path.sep}`) && !path.isAbsolute(relative);
        });
        if (withinRoots)
          notifyFileChange(dependent, uri, 2);
      }
    }),
    vscode.workspace.onDidCloseTextDocument((document) => {
      const uri = document.uri.toString();
      const session = documentSessions.get(uri);
      documents.delete(uri);
      diagnostics.delete(document.uri);
      documentSessions.delete(uri);
      if (!session)
        return;

      closeSnapshot(session, uri);
      session.pendingSnapshots.delete(uri);
      session.documents.delete(uri);
      if (session.documents.size === 0) {
        sessions.delete(session.key);
        disposeSession(session);
      }
    }),
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration("pipelang"))
        restart();
    }),
    vscode.workspace.onDidGrantWorkspaceTrust(restart),
    vscode.languages.registerHoverProvider(selector, {
      async provideHover(document, position, token) {
        const result = await query("textDocument/hover", document, position, token);
        if (!result)
          return null;

        const contents = new vscode.MarkdownString();
        if (result.contents.kind === "markdown")
          contents.appendMarkdown(result.contents.value);
        else
          contents.appendCodeblock(result.contents.value, "pipelang");
        return new vscode.Hover(contents, editorRange(result.range));
      }
    }),
    vscode.languages.registerDefinitionProvider(selector, {
      async provideDefinition(document, position, token) {
        const result = await query("textDocument/definition", document, position, token);
        return result ? new vscode.Location(vscode.Uri.parse(result.uri), editorRange(result.range)) : null;
      }
    }),
    vscode.languages.registerCompletionItemProvider(selector, {
      async provideCompletionItems(document, position, token) {
        const result = await query("textDocument/completion", document, position, token);
        const keywords = PIPELANG_COMPLETION_KEYWORDS.map((keyword) => new vscode.CompletionItem(keyword, vscode.CompletionItemKind.Keyword));
        return [...(result || []).map((item) => {
          const completion = new vscode.CompletionItem(item.label, vscode.CompletionItemKind.Variable);
          completion.detail = item.detail;
          return completion;
        }), ...keywords];
      }
    })
  );
  context.subscriptions.push(
    vscode.languages.registerDeclarationProvider(selector, {
      async provideDeclaration(document, position, token) {
        const result = await query("textDocument/declaration", document, position, token);
        return result ? new vscode.Location(vscode.Uri.parse(result.uri), editorRange(result.range)) : null;
      }
    }),
    vscode.languages.registerReferenceProvider(selector, {
      async provideReferences(document, position, referenceContext, token) {
        const result = await query("textDocument/references", document, position, token, { context: referenceContext });
        return (result || []).map((item) => new vscode.Location(vscode.Uri.parse(item.uri), editorRange(item.range)));
      }
    }),
    vscode.languages.registerRenameProvider(selector, {
      async prepareRename(document, position, token) {
        const result = await query("textDocument/prepareRename", document, position, token);
        if (!result) throw new Error("Only compiler-bound locals, parameters and safe source methods can be renamed currently");
        return { range: editorRange(result.range), placeholder: result.placeholder };
      },
      async provideRenameEdits(document, position, newName, token) {
        const openSnapshots = () => new Map(vscode.workspace.textDocuments.filter((item) => item.uri.scheme === "file")
          .map((item) => [fileIdentity(item.uri), { document: item, version: item.version }]));
        const original = openSnapshots();
        const result = await query("textDocument/rename", document, position, token, { newName });
        if (!result) return null;

        const current = openSnapshots();
        for (const { textDocument } of result.documentChanges) {
          const identity = fileIdentity(textDocument.uri);
          const before = original.get(identity);
          const after = current.get(identity);
          if (before?.document !== after?.document || before?.version !== after?.version ||
            (after?.version ?? null) !== textDocument.version)
            return null;
        }

        const edit = new vscode.WorkspaceEdit();
        for (const change of result.documentChanges)
          edit.set(vscode.Uri.parse(change.textDocument.uri), change.edits.map((item) => new vscode.TextEdit(editorRange(item.range), item.newText)));
        return edit;
      }
    }),
    vscode.languages.registerDocumentSymbolProvider(selector, {
      async provideDocumentSymbols(document, token) {
        const result = await query("textDocument/documentSymbol", document, null, token);
        return (result || []).map((item) => new vscode.DocumentSymbol(item.name, item.detail ?? "",
          editorSymbolKind(item.kind),
          editorRange(item.range), editorRange(item.selectionRange)));
      }
    }),
    vscode.languages.registerWorkspaceSymbolProvider({
      async provideWorkspaceSymbols(search, token) {
        const requests = [...sessions.values()].map(async (session) => {
          await session.initialization;
          const result = await session.client.request("workspace/symbol", { query: search }, token);
          return sessions.get(session.key) === session ? result || [] : [];
        });
        const completed = await Promise.allSettled(requests);
        if (token?.isCancellationRequested)
          return [];

        const symbols = completed.flatMap((result) => result.status === "fulfilled" ? result.value : []);
        return symbols.map((item) => new vscode.SymbolInformation(item.name,
          editorSymbolKind(item.kind), "",
          new vscode.Location(vscode.Uri.parse(item.location.uri), editorRange(item.location.range))));
      }
    }),
    vscode.languages.registerDocumentSemanticTokensProvider(selector, {
      async provideDocumentSemanticTokens(document, token) {
        const result = await query("textDocument/semanticTokens/full", document, null, token);
        return new vscode.SemanticTokens(new Uint32Array(result?.data || []));
      }
    }, new vscode.SemanticTokensLegend(["variable", "parameter", "property", "method", "type"], ["declaration"])),
    vscode.languages.registerInlayHintsProvider(selector, {
      async provideInlayHints(document, requestedRange, token) {
        const result = await query("textDocument/inlayHint", document, null, token, { range: {
          start: { line: requestedRange.start.line, character: requestedRange.start.character },
          end: { line: requestedRange.end.line, character: requestedRange.end.character }
        } });
        return (result || []).map((item) => {
          const kind = item.kind === 2 ? vscode.InlayHintKind.Parameter : vscode.InlayHintKind.Type;
          const hint = new vscode.InlayHint(new vscode.Position(item.position.line, item.position.character), item.label, kind);
          hint.paddingLeft = item.paddingLeft;
          hint.paddingRight = item.paddingRight;
          return hint;
        });
      }
    }),
    vscode.languages.registerFoldingRangeProvider(selector, {
      async provideFoldingRanges(document, _context, token) {
        const result = await query("textDocument/foldingRange", document, null, token);
        return (result || []).map((item) => new vscode.FoldingRange(item.startLine, item.endLine));
      }
    })
  );

  const editorEdit = (result: WorkspaceEdit) => {
    const edit = new vscode.WorkspaceEdit();
    for (const change of result.documentChanges || [])
      edit.set(vscode.Uri.parse(change.textDocument.uri), change.edits.map((item) => new vscode.TextEdit(editorRange(item.range), item.newText)));
    return edit;
  };
  const applyCheckedEdit = "pipelang.applyCheckedEdit";
  context.subscriptions.push(
    vscode.commands.registerCommand(applyCheckedEdit, async (result: WorkspaceEdit, snapshot: string, range: L.Range) => {
      if (result.documentChanges.length !== 1)
        return false;

      const { uri, version } = result.documentChanges[0].textDocument;
      const document = documents.get(uri);
      const isCurrent = () => document && documents.get(uri) === document &&
        document.version === version && document.getText() === snapshot;
      if (!document || !isCurrent())
        return false;

      const actions = await query("textDocument/codeAction", document, null, undefined, { range });
      if (!isCurrent() || !actions?.some((item) => JSON.stringify(item.edit) === JSON.stringify(result)))
        return false;

      return vscode.workspace.applyEdit(editorEdit(result));
    }),
    vscode.languages.registerDocumentFormattingEditProvider(selector, {
      async provideDocumentFormattingEdits(document, options, token) {
        const result = await query("textDocument/formatting", document, null, token, { options });
        return (result || []).map((item) => new vscode.TextEdit(editorRange(item.range), item.newText));
      }
    }),
    vscode.languages.registerDocumentRangeFormattingEditProvider(selector, {
      async provideDocumentRangeFormattingEdits(document, requestedRange, options, token) {
        const result = await query("textDocument/rangeFormatting", document, null, token, { options, range: {
          start: { line: requestedRange.start.line, character: requestedRange.start.character },
          end: { line: requestedRange.end.line, character: requestedRange.end.character }
        } });
        return (result || []).map((item) => new vscode.TextEdit(editorRange(item.range), item.newText));
      }
    }),
    vscode.languages.registerCodeActionsProvider(selector, {
      async provideCodeActions(document, requestedRange, _context, token) {
        const range = {
          start: { line: requestedRange.start.line, character: requestedRange.start.character },
          end: { line: requestedRange.end.line, character: requestedRange.end.character }
        };
        const result = await query("textDocument/codeAction", document, null, token, { range });
        return (result || []).map((item) => {
          const action = new vscode.CodeAction(item.title, vscode.CodeActionKind.RefactorRewrite);
          action.command = { command: applyCheckedEdit, title: item.title, arguments: [item.edit, document.getText(), range] };
          return action;
        });
      }
    }, { providedCodeActionKinds: [vscode.CodeActionKind.RefactorRewrite] })
  );

  const hierarchyMetadata = new WeakMap<vscode.CallHierarchyItem, HierarchyItem>();
  function hierarchyItem(item: HierarchyItem) {
    const value = new vscode.CallHierarchyItem(item.kind === 9 ? vscode.SymbolKind.Constructor : vscode.SymbolKind.Method,
      item.name, item.detail || "", vscode.Uri.parse(item.uri), editorRange(item.range), editorRange(item.selectionRange));
    hierarchyMetadata.set(value, item);
    return value;
  }
  async function hierarchyQuery<K extends "callHierarchy/incomingCalls" | "callHierarchy/outgoingCalls">(method: K,
    item: vscode.CallHierarchyItem,
    token: vscode.CancellationToken): Promise<Results[K]> {
    const metadata = hierarchyMetadata.get(item);
    const uri = metadata?.data?.analysisUri;
    const session = uri && documentSessions.get(uri);
    if (!session)
      return [];

    await session.client.ready;
    const result = await session.client.request(method, { item: metadata }, token);
    return documentSessions.get(uri) === session && !token?.isCancellationRequested ? result || [] : [];
  }
  context.subscriptions.push(
    vscode.languages.registerTypeDefinitionProvider(selector, {
      async provideTypeDefinition(document, position, token) {
        const result = await query("textDocument/typeDefinition", document, position, token);
        return result ? new vscode.Location(vscode.Uri.parse(result.uri), editorRange(result.range)) : null;
      }
    }),
    vscode.languages.registerImplementationProvider(selector, {
      async provideImplementation(document, position, token) {
        const result = await query("textDocument/implementation", document, position, token);
        return (result || []).map((item) => new vscode.Location(vscode.Uri.parse(item.uri), editorRange(item.range)));
      }
    }),
    vscode.languages.registerSignatureHelpProvider(selector, {
      async provideSignatureHelp(document, position, token) {
        const result = await query("textDocument/signatureHelp", document, position, token);
        if (!result)
          return null;

        const help = new vscode.SignatureHelp();
        help.activeSignature = result.activeSignature;
        help.activeParameter = result.activeParameter;
        help.signatures = result.signatures.map((item) => {
          const signature = new vscode.SignatureInformation(item.label, editorDocumentation(item.documentation));
          signature.parameters = item.parameters.map((parameter) =>
            new vscode.ParameterInformation(parameter.label, editorDocumentation(parameter.documentation)));
          return signature;
        });
        return help;
      }
    }, "(", ","),
    vscode.languages.registerCallHierarchyProvider(selector, {
      async prepareCallHierarchy(document, position, token) {
        const result = await query("textDocument/prepareCallHierarchy", document, position, token);
        return (result || []).map(hierarchyItem);
      },
      async provideCallHierarchyIncomingCalls(item, token) {
        const result = await hierarchyQuery("callHierarchy/incomingCalls", item, token);
        return result.map((call) => new vscode.CallHierarchyIncomingCall(hierarchyItem(call.from), call.fromRanges.map(editorRange)));
      },
      async provideCallHierarchyOutgoingCalls(item, token) {
        const result = await hierarchyQuery("callHierarchy/outgoingCalls", item, token);
        return result.map((call) => new vscode.CallHierarchyOutgoingCall(hierarchyItem(call.to), call.fromRanges.map(editorRange)));
      }
    })
  );

  vscode.workspace.textDocuments.forEach(open);
  return () => {
    disposeSessions();
    const pending = [];
    for (const stopping of stoppingByFolder.values())
      pending.push(...stopping);
    return Promise.all(pending);
  };
}

function activateStandaloneDiagnostics(context: vscode.ExtensionContext) {
  const diagnostics = vscode.languages.createDiagnosticCollection("pipelang-standalone");
  const timers = new Map<string, NodeJS.Timeout>();
  const requests = new Map<string, AbortController>();
  const keyFor = (document: vscode.TextDocument) => document.uri.toString();
  const cancel = (key: string) => {
    clearTimeout(timers.get(key));
    timers.delete(key);
    const request = requests.get(key);
    if (request) request.abort();
    requests.delete(key);
  };
  const refresh = async (document: vscode.TextDocument) => {
    const key = keyFor(document);
    timers.delete(key);
    const configuration = vscode.workspace.getConfiguration("pipelang", document.uri);
    const binary = configuration.get("executablePath") || (process.platform === "win32" ? "pipelang.exe" : "pipelang");
    const request = new AbortController();
    requests.set(key, request);
    const version = document.version;
    const result = await runPipeLangCheck(document, binary, {
      timeoutMs: configuration.get("diagnostics.timeoutMs", 10000),
      maxOutputBytes: configuration.get("diagnostics.maxOutputBytes", 4194304),
      signal: request.signal
    });
    if (requests.get(key) !== request) return;
    requests.delete(key);
    if (request.signal.aborted || document.version !== version) return;
    if (result) diagnostics.set(document.uri, pipeLangEditorDiagnostics(document, result));
    else diagnostics.delete(document.uri);
  };
  const schedule = (document: vscode.TextDocument) => {
    if (!vscode.workspace.isTrusted || !document || document.languageId !== "pipelang" ||
      document.uri.scheme !== "file" || modelSettings(document)) return;
    const key = keyFor(document);
    cancel(key);
    timers.set(key, setTimeout(() => { void refresh(document); }, 150));
  };
  context.subscriptions.push(diagnostics,
    vscode.workspace.onDidOpenTextDocument(schedule),
    vscode.workspace.onDidGrantWorkspaceTrust(() => vscode.workspace.textDocuments.forEach(schedule)),
    vscode.workspace.onDidChangeTextDocument((event) => schedule(event.document)),
    vscode.workspace.onDidSaveTextDocument(schedule),
    vscode.workspace.onDidCloseTextDocument((document) => { cancel(keyFor(document)); diagnostics.delete(document.uri); }),
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (!event.affectsConfiguration("pipelang"))
        return;

      for (const key of new Set([...timers.keys(), ...requests.keys()]))
        cancel(key);
      diagnostics.clear();
      vscode.workspace.textDocuments.forEach(schedule);
    }),
    { dispose: () => { for (const key of new Set([...timers.keys(), ...requests.keys()])) cancel(key); } }
  );
  for (const document of vscode.workspace.textDocuments) schedule(document);
}

let stopModelEditor: ReturnType<typeof activateModelEditor> | undefined;

/** Register diagnostics and language features for the extension host. */
function activate(context: vscode.ExtensionContext) {
  activateStandaloneDiagnostics(context);
  stopModelEditor = activateModelEditor(context);
}

/** Wait for every retiring server before the host unloads this extension. */
function deactivate() {
  return stopModelEditor?.();
}

export { activate, deactivate };
export const __test = {
  PIPELANG_COMPLETION_KEYWORDS, pipeLangPosition, pipeLangRange, pipeLangEditorDiagnostics, runPipeLangCheck
};
