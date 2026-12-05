// @ts-check
const vscode = require("vscode");
const childProcess = require("child_process");
const path = require("path");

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

function pipeLangDiagnosticSeverity(severity) {
  switch (severity) {
    case "warning": return vscode.DiagnosticSeverity.Warning;
    case "error":
    default: return vscode.DiagnosticSeverity.Error;
  }
}

function pipeLangPosition(position) {
  const line = Math.max(0, Number(position?.line || 1) - 1);
  const column = Math.max(0, Number(position?.utf16_column || position?.column || 1) - 1);
  return new vscode.Position(line, column);
}

function pipeLangRange(range) {
  return new vscode.Range(pipeLangPosition(range?.start), pipeLangPosition(range?.end));
}

function editorDocumentation(documentation) {
  return documentation?.kind === "markdown" ? new vscode.MarkdownString(documentation.value) : documentation?.value;
}

function pipeLangEditorDiagnostics(document, diagnostics) {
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


function runPipeLangCheck(document, binary, options, execute = childProcess.execFile) {
  return new Promise((resolve) => {
    if (typeof binary !== "string" || !binary || binary.includes("\0")) {
      resolve(null);
      return;
    }
    const timeoutMs = Number.isSafeInteger(options.timeoutMs) && options.timeoutMs >= 100
      ? options.timeoutMs : 10000;
    const maxOutputBytes = Number.isSafeInteger(options.maxOutputBytes) && options.maxOutputBytes >= 1024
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
          const payload = JSON.parse(stdout);
          resolve(payload && payload.schema === 1 && Array.isArray(payload.diagnostics) ? payload.diagnostics : null);
        } catch {
          resolve(null);
        }
      });
    child.stdin.on("error", () => {});
    child.stdin.end(document.getText(), "utf8");
  });
}

function activateModelEditor(context) {
  const { LanguageClient } = require("./language-client");
  const diagnostics = vscode.languages.createDiagnosticCollection("pipelang");
  const output = vscode.window.createOutputChannel("PipeLang Language Server");
  let client;
  let generation = 0;
  const documents = new Map();
  const selector = { language: "pipelang", scheme: "file" };
  const isSupported = (document) => document?.languageId === "pipelang" && document.uri.scheme === "file";
  const editorRange = (value) => new vscode.Range(value.start.line, value.start.character, value.end.line, value.end.character);
  const symbolKinds = {
    5: vscode.SymbolKind.Class,
    6: vscode.SymbolKind.Method,
    8: vscode.SymbolKind.Field,
    10: vscode.SymbolKind.Enum,
    11: vscode.SymbolKind.Interface,
    23: vscode.SymbolKind.Struct
  };
  const editorSymbolKind = (kind) => symbolKinds[kind] ?? vscode.SymbolKind.Variable;


  function publish(params) {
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

  async function start() {
    const currentGeneration = ++generation;
    client?.dispose();
    diagnostics.clear();
    client = undefined;
    if (!vscode.workspace.isTrusted) return;

    const configuration = vscode.workspace.getConfiguration("pipelang");
    const next = new LanguageClient({
      executablePath: configuration.get("modelCompilerPath", ""),
      sourceRoots: configuration.get("sourceRoots", []),
      timeoutMs: configuration.get("diagnostics.timeoutMs", 10000),
      maxOutputBytes: configuration.get("diagnostics.maxOutputBytes", 4194304)
    }, (method, params) => {
      if (currentGeneration !== generation) return;
      if (method === "textDocument/publishDiagnostics") publish(params);
      if (method === "window/logMessage") output.appendLine(params.message);
    }, (error) => output.appendLine(error.message));
    client = next;
    await next.ready;
    if (currentGeneration !== generation) return;

    for (const document of documents.values()) open(document);
  }

  function open(document) {
    if (!isSupported(document)) return;

    documents.set(document.uri.toString(), document);
    client?.notify("textDocument/didOpen", { textDocument: {
      uri: document.uri.toString(), languageId: "pipelang", version: document.version, text: document.getText()
    } });
  }

  async function query(method, document, position, token, parameters = {}) {
    const selected = client;
    if (!selected || !vscode.workspace.isTrusted) return null;

    await selected.ready;
    const version = document.version;
    const result = await selected.request(method, { textDocument: { uri: document.uri.toString() },
      position: position ? { line: position.line, character: position.character } : undefined, ...parameters }, token);
    if (selected !== client || document.version !== version || token?.isCancellationRequested) return null;

    return result;
  }

  context.subscriptions.push(diagnostics, output,
    { dispose: () => { ++generation; client?.dispose(); } },
    vscode.workspace.onDidOpenTextDocument(open),
    vscode.workspace.onDidChangeTextDocument(({ document, contentChanges }) => {
      if (!isSupported(document)) return;

      diagnostics.delete(document.uri);
      client?.notify("textDocument/didChange", { textDocument: { uri: document.uri.toString(), version: document.version },
        contentChanges: contentChanges?.length ? contentChanges.map((change) => ({
          text: change.text,
          range: { start: { line: change.range.start.line, character: change.range.start.character },
            end: { line: change.range.end.line, character: change.range.end.character } }
        })) : [{ text: document.getText() }] });
    }),
    vscode.workspace.onDidSaveTextDocument((document) => {
      if (isSupported(document)) client?.notify("textDocument/didSave", { textDocument: { uri: document.uri.toString() } });
    }),
    vscode.workspace.onDidCloseTextDocument((document) => {
      documents.delete(document.uri.toString());
      diagnostics.delete(document.uri);
      client?.notify("textDocument/didClose", { textDocument: { uri: document.uri.toString() } });
    }),
    vscode.workspace.onDidChangeConfiguration((event) => {
      if (event.affectsConfiguration("pipelang")) void start().catch((error) => output.appendLine(error.message));
    }),
    vscode.workspace.onDidGrantWorkspaceTrust(() => { void start().catch((error) => output.appendLine(error.message)); }),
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
        const result = await query("textDocument/rename", document, position, token, { newName });
        if (!result) return null;

        const edit = new vscode.WorkspaceEdit();
        for (const change of result.documentChanges)
          edit.set(vscode.Uri.parse(change.textDocument.uri), change.edits.map((item) => new vscode.TextEdit(editorRange(item.range), item.newText)));
        return edit;
      }
    }),
    vscode.languages.registerDocumentSymbolProvider(selector, {
      async provideDocumentSymbols(document, token) {
        const result = await query("textDocument/documentSymbol", document, null, token);
        return (result || []).map((item) => new vscode.DocumentSymbol(item.name, item.detail,
          editorSymbolKind(item.kind),
          editorRange(item.range), editorRange(item.selectionRange)));
      }
    }),
    vscode.languages.registerWorkspaceSymbolProvider({
      async provideWorkspaceSymbols(search, token) {
        const selected = client;
        if (!selected) return [];

        await selected.ready;
        const result = await selected.request("workspace/symbol", { query: search }, token);
        if (selected !== client || token.isCancellationRequested) return [];

        return (result || []).map((item) => new vscode.SymbolInformation(item.name,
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

  const editorEdit = (result) => {
    const edit = new vscode.WorkspaceEdit();
    for (const change of result.documentChanges || [])
      edit.set(vscode.Uri.parse(change.textDocument.uri), change.edits.map((item) => new vscode.TextEdit(editorRange(item.range), item.newText)));
    return edit;
  };
  context.subscriptions.push(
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
        const result = await query("textDocument/codeAction", document, null, token, { range: {
          start: { line: requestedRange.start.line, character: requestedRange.start.character },
          end: { line: requestedRange.end.line, character: requestedRange.end.character }
        } });
        return (result || []).map((item) => {
          const action = new vscode.CodeAction(item.title, vscode.CodeActionKind.RefactorRewrite);
          action.edit = editorEdit(item.edit);
          return action;
        });
      }
    }, { providedCodeActionKinds: [vscode.CodeActionKind.RefactorRewrite] })
  );

  const hierarchyMetadata = new Map();
  const hierarchyKey = (item) => `${item.uri.toString()}:${item.selectionRange.start.line}:${item.selectionRange.start.character}`;
  function hierarchyItem(item) {
    const value = new vscode.CallHierarchyItem(item.kind === 9 ? vscode.SymbolKind.Constructor : vscode.SymbolKind.Method,
      item.name, item.detail || "", vscode.Uri.parse(item.uri), editorRange(item.range), editorRange(item.selectionRange));
    if (hierarchyMetadata.size >= 4096)
      hierarchyMetadata.clear();
    hierarchyMetadata.set(hierarchyKey(value), item);
    return value;
  }
  async function hierarchyQuery(method, item, token) {
    const selected = client;
    const metadata = hierarchyMetadata.get(hierarchyKey(item));
    if (!selected || !metadata)
      return [];

    await selected.ready;
    const result = await selected.request(method, { item: metadata }, token);
    return selected === client && !token.isCancellationRequested ? result || [] : [];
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

  for (const document of vscode.workspace.textDocuments) {
    if (isSupported(document)) documents.set(document.uri.toString(), document);
  }
  void start().catch((error) => output.appendLine(error.message));
}

function activateStandaloneDiagnostics(context) {
  const diagnostics = vscode.languages.createDiagnosticCollection("pipelang");
  const timers = new Map();
  const requests = new Map();
  const keyFor = (document) => document.uri.toString();
  const cancel = (key) => {
    clearTimeout(timers.get(key));
    timers.delete(key);
    const request = requests.get(key);
    if (request) request.abort();
    requests.delete(key);
  };
  const refresh = async (document) => {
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
  const schedule = (document) => {
    if (!vscode.workspace.isTrusted || !document || document.languageId !== "pipelang" || document.uri.scheme !== "file") return;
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
    { dispose: () => { for (const key of new Set([...timers.keys(), ...requests.keys()])) cancel(key); } },
    vscode.languages.registerCompletionItemProvider({ language: "pipelang", scheme: "file" }, {
      provideCompletionItems() {
        return PIPELANG_COMPLETION_KEYWORDS.map((keyword) => new vscode.CompletionItem(keyword, vscode.CompletionItemKind.Keyword));
      }
    })
  );
  for (const document of vscode.workspace.textDocuments) schedule(document);
}

function activate(context) {
  let subscriptions = [];
  let useModelEditor;
  const dispose = () => {
    for (const subscription of subscriptions)
      subscription.dispose();
    subscriptions = [];
  };
  const refresh = () => {
    const configuration = vscode.workspace.getConfiguration("pipelang");
    const sourceRoots = configuration.get("sourceRoots", []);
    const selected = Boolean(configuration.get("modelCompilerPath")) ||
      (Array.isArray(sourceRoots) && sourceRoots.length > 0);
    if (selected === useModelEditor)
      return;

    dispose();
    useModelEditor = selected;
    const mode = { subscriptions };
    if (selected)
      activateModelEditor(mode);
    else
      activateStandaloneDiagnostics(mode);
  };

  context.subscriptions.push({ dispose }, vscode.workspace.onDidChangeConfiguration((event) => {
    if (event.affectsConfiguration("pipelang"))
      refresh();
  }));
  refresh();
}

function deactivate() {}

module.exports = { activate, deactivate, __test: {
  PIPELANG_COMPLETION_KEYWORDS, pipeLangPosition, pipeLangRange, pipeLangEditorDiagnostics, runPipeLangCheck
} };
