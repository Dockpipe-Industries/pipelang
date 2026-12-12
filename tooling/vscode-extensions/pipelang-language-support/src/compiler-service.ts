// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type * as M from "./analysis";
import type { Range } from "vscode-languageserver-types";
import childProcess = require("child_process");
import path = require("path");
import { collectSources, sourceOffset, createSourceIndex } from "./source-project";
import { DOCUMENTATION_PROTOCOL, normalizeDocumentationGraph } from "./api-documentation";

/** Convert compiler byte offsets to editor UTF-16 positions for this exact source snapshot. */
function normalizeAnalysis(result: M.CompilerReply | M.IndexReply,
  modules: M.SourceModule[],
  document: Pick<M.Source, "fileName">,
  expectedProtocol = "pipelang.native-model-analysis.v1"): M.Analysis {
  if (!result || result.protocol !== expectedProtocol || !Array.isArray(result.diagnostics))
    throw new Error(`Compiler does not support ${expectedProtocol}`);

  const byPath = new Map(modules.map((item) => [item.path, item]));
  const byName = new Map<string | undefined, M.SourceModule>();
  for (const item of modules) {
    if (!byName.has(item.name))
      byName.set(item.name, item);
  }
  const coordinates = new Map(modules.map((item) => [item.path, createSourceIndex(item.source)]));
  const emptyCoordinates = createSourceIndex("");
  const moduleFor = (item: M.SourceSpan) => byPath.get(item.path) || byName.get(item.module);
  const coordinatesFor = (item: M.SourceSpan) => coordinates.get(moduleFor(item)?.path ?? "") || emptyCoordinates;
  const fileFor = (item: M.SourceSpan) => moduleFor(item)?.fileName || document.fileName;
  const locationFor = (item: M.SourceSpan) => ({ file: fileFor(item), ...coordinatesFor(item).range(item.offset, item.length) });
  const graph = typeof result.documentation_graph === "object" ? result.documentation_graph : undefined;
  const { declarations, aliases, references } = normalizeDocumentationGraph(graph, (filePath, offset, length) => {
    const module = byPath.get(filePath);
    if (!module || !Number.isSafeInteger(offset) || !Number.isSafeInteger(length))
      return undefined;

    return locationFor({ path: filePath, offset, length });
  });
  const symbols = (result.symbols || []).map((item) => {
    const file = fileFor(item);
    const { definition, ...fields } = item;
    const symbol: M.CheckedSymbol = { ...fields, isDeclaration: item.declaration === true,
      range: { file, ...coordinatesFor(item).range(item.offset, item.length) } };
    if (Number.isSafeInteger(item.scope_start)
      && Number.isSafeInteger(item.scope_end))
      symbol.scope = coordinatesFor(item).range(item.scope_start!, item.scope_end! - item.scope_start!);

    if (Number.isSafeInteger(item.declaration_offset)) {
      const target = modules.find((module) => module.path === (item.declaration_path || item.path)) || moduleFor(item);
      symbol.definition = { file: target?.fileName || file, ...(coordinates.get(target?.path ?? "") || emptyCoordinates).range(item.declaration_offset!, Buffer.byteLength(item.name, "utf8")) };
    } else if (item.declaration === true) {
      symbol.definition = symbol.range;
    }
    if (item.type_definition)
      symbol.typeDefinition = locationFor(item.type_definition);
    if (item.definition)
      symbol.definition = { ...locationFor(item.definition), kind: item.definition.kind };
    if (item.kind === "type-use")
      symbol.documentation = aliases.get(definition?.id ?? "");
    return symbol;
  });
  const documentationDiagnostics = graph?.protocol === DOCUMENTATION_PROTOCOL ? graph.diagnostics : [];
  const diagnosticFor = (item: M.CompilerReply["diagnostics"][number]) => {
    const file = fileFor(item);
    return { code: item.code, severity: 1 as const, source: "PipeLang", message: String(item.message), file,
      range: coordinatesFor(item).range(item.offset || 0, item.length || 1) };
  };
  const semanticDiagnostics = result.diagnostics.map(diagnosticFor);
  const diagnostics = [...semanticDiagnostics, ...documentationDiagnostics.map(diagnosticFor)];
  const methods = (result.methods || []).map((item) => ({ ...item, range: locationFor(item),
    documentation: aliases.get(item.id),
    extent: Number.isSafeInteger(item.end_offset) ? coordinatesFor(item).range(item.offset, item.end_offset! - item.offset) : undefined,
    implementations: (item.implementations || []).map((target) => ({ ...target, range: locationFor(target) })) }));
  const types = (result.types || []).map((item) => ({ ...item, range: locationFor(item), documentation: aliases.get(item.id) }));
  const calls = (result.calls || []).map((item) => ({ ...item, range: locationFor(item),
    documentation: aliases.get(item.callable),
    definition: item.definition ? { ...item.definition, range: locationFor(item.definition) } : undefined,
    arguments: (item.arguments || []).map((argument) => coordinatesFor(item).range(argument.offset, argument.length)),
    argumentStarts: item.argument_starts?.map((offset) => coordinatesFor(item).position(offset)),
    openParen: Number.isSafeInteger(item.open_paren) ? coordinatesFor(item).position(item.open_paren!) : undefined,
    closeParen: Number.isSafeInteger(item.close_paren) ? coordinatesFor(item).position(item.close_paren!) : undefined }));
  return { symbols, diagnostics, semanticDiagnostics, methods, types, calls,
    documentationDeclarations: declarations, documentationReferences: references,
    sources: modules.map((item) => ({ fileName: item.fileName, text: item.source })) };
}

let activeDiscovery: ReturnType<typeof collectSources> | undefined;

async function discoverSources(document: M.Snapshot,
  roots: string[],
  signal: AbortSignal,
  deadline: number) {
  if (signal.aborted || Date.now() >= deadline)
    throw new Error("PipeLang source discovery cancelled or timed out");
  // Directory operations may remain in the OS after cancellation. Keep at most one live scan.
  if (activeDiscovery) {
    const error: Error & { discoverySettled?: Promise<void> } = new Error("A previous PipeLang source scan is still stopping");
    error.discoverySettled = activeDiscovery.then(() => {}, () => {});
    throw error;
  }

  const controller = new AbortController();
  let stop!: () => void;
  const cancelled = new Promise<never>((_, reject) => {
    stop = () => {
      controller.abort();
      reject(new Error("PipeLang source discovery cancelled or timed out"));
    };
  });
  signal.addEventListener("abort", stop, { once: true });
  const timer = setTimeout(stop, Math.max(0, deadline - Date.now()));
  const discovery = collectSources(document, roots, document.overlays, controller.signal)
    .finally(() => { activeDiscovery = undefined; });
  activeDiscovery = discovery;
  try {
    return await Promise.race([discovery, cancelled]);
  } finally {
    clearTimeout(timer);
    signal.removeEventListener("abort", stop);
  }
}

/** Enforce a shared deadline including discovery and wait for child teardown on abort. */
function compilerRequest<T>(request: object,
  document: Pick<M.Source, "fileName">,
  settings: Pick<M.Settings, "executablePath" | "maxOutputBytes">,
  signal: AbortSignal,
  execute: typeof childProcess.execFile,
  deadline: number): Promise<T> {
  const input = JSON.stringify(request);
  if (Buffer.byteLength(input, "utf8") > 4194304)
    throw new Error("PipeLang compiler input exceeds its 4 MiB limit");
  if (signal.aborted)
    throw new Error("PipeLang analysis cancelled");

  const remaining = deadline - Date.now();
  if (remaining <= 0)
    throw new Error("PipeLang analysis time limit exceeded");

  return new Promise((resolve, reject) => {
    let child: childProcess.ChildProcess;
    let timedOut = false;
    const timer = setTimeout(() => {
      timedOut = true;
      child?.kill("SIGKILL");
    }, remaining);
    const finish = (error: childProcess.ExecFileException | null, stdout: string) => {
      clearTimeout(timer);
      if (timedOut) {
        reject(new Error("PipeLang analysis time limit exceeded"));
        return;
      }
      if (error && (error.killed || error.name === "AbortError" || !Number.isInteger(error.code))) {
        reject(error);
        return;
      }

      try {
        resolve(JSON.parse(stdout));
      } catch (failure) {
        reject(failure);
      }
    };
    try {
      child = execute(settings.executablePath, [],
        { cwd: path.dirname(document.fileName), shell: false, windowsHide: true,
          killSignal: "SIGKILL", maxBuffer: settings.maxOutputBytes, signal },
        (error, stdout) => {
          // execFile may report an abort or spawn error before it closes the child.
          if (error && child && child.exitCode === null && child.signalCode === null)
            child.once("close", () => finish(error, stdout));
          else
            finish(error, stdout);
        });
      child.stdin!.on("error", () => {});
      child.stdin!.end(input, "utf8");
    } catch (error) {
      clearTimeout(timer);
      reject(error);
    }
  });
}

/** Index the supplied roots and analyze the entry module's import closure under one deadline. */
async function compile(document: M.Snapshot,
  settings: M.Settings,
  signal: AbortSignal,
  execute = childProcess.execFile) {
  const deadline = Date.now() + settings.timeoutMs;
  const discovered = await discoverSources(document, settings.sourceRoots, signal, deadline);
  const allModules = discovered.map((item, index) => ({ ...item,
    fileName: item.path, path: `sources/${index}/${path.basename(item.path)}` }));
  const sources = allModules.map(({ fileName, ...item }) => item);
  const index = await compilerRequest<M.IndexReply>({ protocol: "pipelang.native-model-index.v1", sources }, document, settings, signal, execute, deadline);
  if (index.protocol !== "pipelang.native-model-index.v1" || !Array.isArray(index.diagnostics))
    throw new Error("Compiler does not support pipelang.native-model-index.v1");
  if (!index.ok)
    return normalizeAnalysis(index, allModules, document, "pipelang.native-model-index.v1");

  if (!Array.isArray(index.fragments))
    throw new Error("Compiler source index omitted fragments");

  const indexed = new Map(index.fragments.map((item) => [item.path, item]));
  const entrySource = allModules.find((item) => item.fileName === document.fileName);
  const entry = indexed.get(entrySource?.path ?? "")?.name;
  if (!entry) {
    const diagnostics = index.diagnostics.filter((item) => item.path === entrySource?.path);
    if (diagnostics.length)
      return normalizeAnalysis({ ...index, diagnostics }, allModules, document, "pipelang.native-model-index.v1");

    throw new Error("Compiler source index omitted the entry document");
  }

  const byName = new Map<string, M.Fragment[]>();
  for (const fragment of index.fragments) {
    if (!byName.has(fragment.name))
      byName.set(fragment.name, []);
    byName.get(fragment.name)!.push(fragment);
  }

  // This graph contains only compiler-supplied module/import identities.
  function importClosure(roots: string[]) {
    const closure = new Set(roots);
    const queue = [...closure];
    for (let cursor = 0; cursor < queue.length; ++cursor) {
      for (const fragment of byName.get(queue[cursor]) || []) {
        for (const imported of fragment.imports) {
          if (closure.has(imported))
            continue;

          closure.add(imported);
          queue.push(imported);
        }
      }
    }
    return closure;
  }

  const closure = importClosure([entry]);
  const modules = allModules.filter((item) => closure.has(indexed.get(item.path)?.name ?? ""))
    .map((item) => ({ ...item, name: indexed.get(item.path)!.name }));
  const analysis: { protocol: string; modules: typeof sources; entry: string; include_documentation?: boolean } = { protocol: "pipelang.native-model-analysis.v1",
    modules: modules.map(({ fileName, ...item }) => item), entry };
  const documentationSupported = index.documentation_graph === DOCUMENTATION_PROTOCOL;
  if (documentationSupported)
    analysis.include_documentation = true;
  let response;
  try {
    response = await compilerRequest<M.CompilerReply>(analysis, document, settings, signal, execute, deadline);
  } catch (error) {
    if (!analysis.include_documentation || !error || typeof error !== "object" ||
      !("code" in error) || error.code !== "ERR_CHILD_PROCESS_STDIO_MAXBUFFER")
      throw error;

    delete analysis.include_documentation;
    response = await compilerRequest<M.CompilerReply>(analysis, document, settings, signal, execute, deadline);
  }
  const result = normalizeAnalysis(response, modules, document);
  if (documentationSupported) {
    result.documentationReferencesComplete = response.documentation_graph?.protocol === DOCUMENTATION_PROTOCOL &&
      !response.documentation_graph.diagnostics.some((item) => item.code === "PLDOC006");
  }
  result.uncheckedCallerModules = importClosure([...byName.keys()].filter((name) => !closure.has(name)));
  return result;
}

export { compile, compilerRequest, normalizeAnalysis };

/** Request formatting with byte offsets and return edits in editor coordinates. */
async function formatDocument(document: M.Source,
  settings: M.Settings,
  signal: AbortSignal,
  options: { tabSize?: number; insertSpaces?: boolean },
  requestedRange?: Range,
  execute = childProcess.execFile) {
  const request: { protocol: string; source: string; tab_size?: number; insert_spaces?: boolean; range_start?: number; range_end?: number } = { protocol: "pipelang.native-model-format.v1", source: document.text,
    tab_size: options.tabSize, insert_spaces: options.insertSpaces };
  if (requestedRange) {
    request.range_start = sourceOffset(document.text, requestedRange.start);
    request.range_end = sourceOffset(document.text, requestedRange.end);
  }

  const result = await compilerRequest<M.FormatReply>(request, document, settings, signal, execute, Date.now() + settings.timeoutMs);
  if (result.protocol !== request.protocol || !Array.isArray(result.diagnostics))
    throw new Error("Compiler does not support pipelang.native-model-format.v1");
  if (!result.ok)
    throw new Error(result.diagnostics.map((item) => item.message).join("; ") || "Compiler refused formatting");
  if (!Array.isArray(result.edits))
    throw new Error("Compiler formatting response omitted edits");

  const coordinates = createSourceIndex(document.text);
  return result.edits.map((edit) => ({ range: coordinates.range(edit.offset, edit.length), newText: edit.text }));
}

export { formatDocument };
