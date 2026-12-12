// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import type { Analysis, Fragment, Source } from "./analysis";
import type { Envelope, RequestParams } from "./messages";
import type { Diagnostic } from "vscode-languageserver-types";
import { fakeCompiler } from "./test-support";
import assert = require("assert");
import { EventEmitter } from "events";
import fs = require("fs/promises");
import os = require("os");
import path = require("path");
import { PassThrough } from "stream";
import { pathToFileURL, fileURLToPath } from "url";
import { spawn } from "child_process";
import { MessageReader, writeMessage, MAX_DOCUMENT_BYTES } from "./protocol";
import { LanguageServer, compile, normalizeAnalysis } from "./language-server";
import { collectSources, sourcePosition } from "./source-project";
import navigation = require("./semantic-navigation");
import { applyChanges } from "./semantic-features";
import { compilerRequest } from "./compiler-service";

interface Publication {
  uri: string;
  version: number;
  diagnostics: Diagnostic[];
}

interface TestMessage extends Envelope {
  params: Publication;
  result: { capabilities: { positionEncoding: string }; contents: { value: string } };
}

const fixtureRange = { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } };

function request(id: number, method: string, params: object | null) {
  return { jsonrpc: "2.0", id, method, params: params as RequestParams };
}

function notify(server: LanguageServer, method: string, params: RequestParams) {
  server.handle({ jsonrpc: "2.0", method, params });
}

async function testProtocol() {
  const stream = new PassThrough();
  const received: Envelope[] = [];
  const failures = [];
  const reader = new MessageReader((message) => received.push(message), (error) => failures.push(error));
  stream.on("data", (chunk) => {
    for (const byte of chunk) reader.push(Buffer.from([byte]));
  });
  writeMessage(stream, request(1, "hello", { text: "😀" }));
  writeMessage(stream, request(2, "hello", {}));
  assert.strictEqual(received.length, 2);
  assert.strictEqual((received[0].params as { text: string }).text, "😀");
  assert.strictEqual(failures.length, 0);

  for (const malformed of ["Content-Length: 4194305\r\n\r\n", "Content-Length: 10\r\nContent-Length: 10\r\n\r\n", "X".repeat(8192)]) {
    const delivered: Envelope[] = [];
    const errors = [];
    new MessageReader((message) => delivered.push(message), (error) => errors.push(error)).push(Buffer.from(malformed));
    assert.deepStrictEqual(delivered, []);
    assert.strictEqual(errors.length, 1);
  }
}

async function testCompilerContract(directory: string) {
  const document = { fileName: path.join(directory, "Main.pipe"), text: 'module Example; public Class Demo { int Get() { var value = 42; return value; } }' };
  const controller = new AbortController();
  let called = false;
  const execute = fakeCompiler((binary, args, settings, callback) => {
    called = true;
    assert.strictEqual(binary, "selected-modelc");
    assert.deepStrictEqual(args, []);
    assert.strictEqual(settings.shell, false);
    assert.strictEqual(settings.signal, controller.signal);
    return { stdin: { on() {}, end(input) {
      const parsed = JSON.parse(input);
      if (parsed.protocol === "pipelang.native-model-index.v1") {
        assert.strictEqual(parsed.sources[0].source, document.text);
        assert.strictEqual(parsed.sources[0].path, "sources/0/Main.pipe");
        queueMicrotask(() => callback(null, JSON.stringify({ protocol: parsed.protocol, ok: true, diagnostics: [],
          fragments: [{ path: parsed.sources[0].path, name: "Example", imports: [] }] })));
        return;
      }
      assert.strictEqual(parsed.protocol, "pipelang.native-model-analysis.v1");
      assert.strictEqual(parsed.entry, "Example");
      assert.strictEqual(parsed.modules[0].source, document.text);
      assert.strictEqual(parsed.modules[0].path, "sources/0/Main.pipe");
      assert.strictEqual(parsed.modules[0].fileName, undefined);
      queueMicrotask(() => callback(null, JSON.stringify({ protocol: parsed.protocol, ok: true, diagnostics: [], symbols: [
        { name: "var", type: "int", offset: document.text.indexOf("var"), length: 3, path: "sources/0/Main.pipe" }
      ] })));
    } } };
  });
  const result = await compile(document, { executablePath: "selected-modelc", sourceRoots: [], timeoutMs: 5000, maxOutputBytes: 4194304 }, controller.signal, execute);
  assert(called);
  assert.strictEqual(result.symbols[0].type, "int");
  assert.strictEqual(result.symbols[0].range.file, document.fileName);
  assert.strictEqual(result.symbols[0].range.start.character, document.text.indexOf("var"));
  await assert.rejects(compile(document, { executablePath: "modelc", sourceRoots: [], timeoutMs: 5000, maxOutputBytes: 1024 }, controller.signal,
    fakeCompiler((_binary, _args, _settings, callback) => {
      queueMicrotask(() => callback(null, '{"schema":1,"diagnostics":[]}'));
      return { stdin: { on() {}, end() {} } };
    })), /does not support/);
}

async function testDocumentationOutputFallback(directory: string) {
  const document = { fileName: path.join(directory, "Fallback.pipe"), text: "public Class Demo {}" };
  const controller = new AbortController();
  const requests: { include_documentation?: boolean }[] = [];
  const execute = fakeCompiler((_binary, _arguments, _settings, callback) => ({
    stdin: { on() {}, end(input) {
      const request = JSON.parse(input);
      requests.push(request);
      if (request.include_documentation) {
        callback({ code: "ERR_CHILD_PROCESS_STDIO_MAXBUFFER" }, "");
        return;
      }
      const response: { protocol: string; ok: boolean; diagnostics: never[]; documentation_graph?: string; fragments?: Fragment[] } = { protocol: request.protocol, ok: true, diagnostics: [] };
      if (request.sources) {
        response.documentation_graph = "pipelang.documentation-graph.v1";
        response.fragments = [{ name: "Fallback", path: request.sources[0].path, imports: [] }];
      }
      callback(null, JSON.stringify(response));
    } }
  }));
  const result = await compile(document, { executablePath: "modelc", sourceRoots: [], timeoutMs: 5000, maxOutputBytes: 1024 }, controller.signal, execute);
  assert.deepStrictEqual(requests.map((item) => item.include_documentation), [undefined, true, undefined]);
  assert.deepStrictEqual(result.diagnostics, []);
  assert.strictEqual(result.documentationReferencesComplete, false);
}

async function testDiscoveryDeadline(directory: string) {
  const actualRealpath = fs.realpath;
  let release!: (value: string) => void;
  fs.realpath = (() => new Promise<string>((resolve) => { release = resolve; })) as unknown as typeof fs.realpath;
  const document = { fileName: path.join(directory, "Delayed.pipe"), text: "public Class Demo {}" };
  const settings = { executablePath: "modelc", maxOutputBytes: 1024, sourceRoots: [], timeoutMs: 100 };
  const signal = new AbortController().signal;
  const neverCompile = fakeCompiler(() => assert.fail("Compiler started after source discovery expired"));
  try {
    await assert.rejects(compile(document, settings, signal, neverCompile), /discovery cancelled or timed out/);
    await assert.rejects(compile(document, settings, signal, neverCompile), /previous PipeLang source scan/);
  } finally {
    fs.realpath = actualRealpath;
    release?.(document.fileName);
    await new Promise(setImmediate);
  }
}

async function testCompilerDeadline(directory: string) {
  const document = { fileName: path.join(directory, "CompilerDeadline.pipe") };
  let killSignal: string | undefined;
  const execute = fakeCompiler((_binary, _arguments, _options, complete) => ({
    stdin: { on() {}, end() {} },
    kill(signal) {
      killSignal = signal;
      complete(Object.assign(new Error("Killed"), { killed: true }));
    }
  }));
  const signal = new AbortController().signal;
  await assert.rejects(compilerRequest({}, document, { executablePath: "modelc", maxOutputBytes: 1024 }, signal, execute, Date.now() + 100),
    /analysis time limit exceeded/);
  assert.strictEqual(killSignal, "SIGKILL");
}

async function testCompilerCancellationWaitsForClose(directory: string) {
  const document = { fileName: path.join(directory, "Cancelled.pipe") };
  const controller = new AbortController();
  const child = Object.assign(new EventEmitter(), {
    exitCode: null, signalCode: null, stdin: { on() {}, end() {} }
  });
  const execute = fakeCompiler((_binary, _arguments, options, complete) => {
    options.signal!.addEventListener("abort", () => complete(Object.assign(new Error("Cancelled"), {
      name: "AbortError"
    })), { once: true });
    return child;
  });
  let settled = false;
  const pending = compilerRequest({}, document, { executablePath: "modelc", maxOutputBytes: 1024 }, controller.signal, execute,
    Date.now() + 5000).catch((error) => {
    settled = true;
    throw error;
  });
  controller.abort();
  await new Promise(setImmediate);
  assert.strictEqual(settled, false);
  child.emit("close");
  await assert.rejects(pending, { name: "AbortError" });
}

function testCompletedChangeBatch() {
  const original = "x".repeat(MAX_DOCUMENT_BYTES);
  const range = (start: number, end: number) => ({ start: { line: 0, character: start }, end: { line: 0, character: end } });
  const changes = [
    { range: range(MAX_DOCUMENT_BYTES, MAX_DOCUMENT_BYTES), text: "y" },
    { range: range(0, 1), text: "" }
  ];
  assert.strictEqual(applyChanges(original, changes), original.slice(1) + "y");
}

async function testSources(directory: string) {
  assert.deepStrictEqual(sourcePosition("😀x\nvar", 7), { line: 1, character: 1 });
  const root = path.join(directory, "src");
  await fs.mkdir(root);
  await fs.writeFile(path.join(root, "A.pipe"), "module A; import B; public Class A {}");
  await fs.writeFile(path.join(root, "B.pipe"), "module B; public Class B {}");
  await fs.writeFile(path.join(root, "B2.pipe"), "module B; public Class C {}");
  await fs.writeFile(path.join(root, "Unused.pipe"), "module Unused; public Class U {}");
  const document = { fileName: path.join(root, "A.pipe"), text: "module A; import B; public Class Unsaved {}" };
  const sources = await collectSources(document, [root]);
  assert.strictEqual(sources.length, 4);
  assert(sources.find((item) => item.path === document.fileName)!.source.includes("Unsaved"));
  assert(sources.some((item) => item.path.endsWith("Unused.pipe")));
  assert.strictEqual((await collectSources(document, [])).length, 1);
  const nested = path.join(root, "nested");
  await fs.mkdir(nested);
  await fs.writeFile(path.join(nested, "Large.pipe"), "x".repeat(4 * 1024 * 1024));
  await fs.writeFile(path.join(root, "Padding.pipe"), " ".repeat(2 * 1024 * 1024));
  const overlay = [{ fileName: path.join(nested, "Large.pipe"), text: " ".repeat(768 * 1024) }];
  const overlapping = await collectSources(document, [root, nested], overlay);
  assert.strictEqual(overlapping.find((item) => item.path === overlay[0].fileName)!.source, overlay[0].text);
  if (process.platform !== "win32") {
    const aliasRoot = path.join(directory, "alias");
    await fs.symlink(root, aliasRoot);
    const aliasDocument = { ...document, fileName: path.join(aliasRoot, "A.pipe") };
    const throughAlias = await collectSources(aliasDocument, [root], overlay);
    assert.strictEqual(throughAlias.filter((item) => path.basename(item.path) === "A.pipe").length, 1);
    assert.strictEqual(throughAlias.find((item) => item.path === aliasDocument.fileName)!.source, document.text);
    await fs.symlink(root, path.join(root, "link"));
    await assert.rejects(collectSources(document, [root], overlay), /symbolic links/);
    await fs.unlink(path.join(root, "link"));
  }
}

async function testSemanticConversion() {
  const text = 'module A; // 😀\nvar value = 2;';
  const byteOffset = Buffer.byteLength(text.slice(0, text.indexOf("var")), "utf8");
  const result = normalizeAnalysis({ protocol: "pipelang.native-model-analysis.v1", ok: true, diagnostics: [], symbols: [
    { name: "var", type: "int", kind: "local", offset: byteOffset, length: 3, path: "sources/0.pipe", scope_start: byteOffset, scope_end: byteOffset + 14 },
    { name: "value", type: "int", kind: "local", offset: byteOffset + 4, length: 5, path: "sources/0.pipe", declaration: true }
  ] }, [{ path: "sources/0.pipe", fileName: "/tmp/A.pipe", name: "A", source: text }], { fileName: "/tmp/A.pipe" });
  assert.deepStrictEqual(result.symbols[0].range.start, { line: 1, character: 0 });
  assert.deepStrictEqual(result.symbols[1].definition!.start, { line: 1, character: 4 });
}

function testDocumentedSignatures(directory: string) {
  const file = path.join(directory, "A.pipe");
  const point = (character: number) => ({ line: 0, character });
  const range = { file, start: point(2), end: point(6) };
  const call = {
    range, path: file, offset: 2, length: 4, caller: "caller", arguments: [], callable: "checked-add", openParen: point(6), closeParen: point(14),
    argumentStarts: [point(7), point(9)],
    signature: {
      kind: "method", name: "Add", qualified_name: "Example.Utility.Add", return_type: "int",
      parameters: [{ name: "left", type: "int" }, { name: "right", type: "int" }]
    },
    documentation: {
      summary: "Add *two* numbers.", typeParameters: {},
      parameters: { right: "Value to add" },
      returns: "The sum",
      references: [{ label: "Example.Utility", target: range }]
    }
  };
  const result = { calls: [call], symbols: [], diagnostics: [] };
  const href = `${pathToFileURL(file).href}#L1,3`;
  const hover = navigation.hover(result, file, point(2));
  assert.deepStrictEqual(hover, {
    contents: { kind: "markdown", value: [
      "```pipelang", "(method) int Example.Utility.Add(int left, int right)", "```", "",
      "Add \\*two\\* numbers\\.", "", "**right** — Value to add", "", "**Returns** — The sum", "",
      `**See also** — [Example\\.Utility](${href})`
    ].join("\n") },
    range: { start: point(2), end: point(6) }
  });
  assert.strictEqual(navigation.hover(result, file, point(6)), null);
  assert.deepStrictEqual(navigation.signatureHelp(result, file, point(9)), {
    activeSignature: 0, activeParameter: 1, signatures: [{
      label: "int Example.Utility.Add(int left, int right)",
      documentation: { kind: "markdown",
        value: `Add \\*two\\* numbers\\.\n\n**Returns** — The sum\n\n**See also** — [Example\\.Utility](${href})` },
      parameters: [
        { label: "int left" },
        { label: "int right", documentation: { kind: "markdown", value: "Value to add" } }
      ]
    }]
  });
  const other = { ...call, callable: "another-checked-overload", definition: { path: "A.pipe", offset: 8, id: "other", length: 4, kind: "method", range } };
  assert.strictEqual(navigation.signatureHelp({ ...result, calls: [call, other] }, file, point(9)), null);
}

async function testServer() {
  const messages: TestMessage[] = [];
  const analyses: { resolve(value: Analysis): void; signal: AbortSignal }[] = [];
  const server = new LanguageServer((message) => messages.push(message as TestMessage), (_document, _settings, signal) => new Promise((resolve) => analyses.push({ resolve, signal })));
  server.handle(request(1, "initialize", { initializationOptions: null }));
  assert.strictEqual(messages[0].result.capabilities.positionEncoding, "utf-16");
  const uri = pathToFileURL(path.join(os.tmpdir(), "Example.pipe")).toString();
  notify(server, "textDocument/didOpen", { textDocument: { uri, version: 1, text: "var value = 2;" } });
  server.handle(request(2, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  await new Promise(setImmediate);
  notify(server, "textDocument/didChange", { textDocument: { uri, version: 2 }, contentChanges: [{ text: "var value = true;" }] });
  assert(analyses[0].signal.aborted);
  assert.strictEqual(messages.find((item) => item.id === 2)!.error!.code, -32801);
  analyses[0].resolve({ diagnostics: [{ file: path.join(os.tmpdir(), "Example.pipe"), code: "stale", message: "stale", range: fixtureRange }], symbols: [] });
  await new Promise(setImmediate);
  assert(!messages.some((item) => item.method === "textDocument/publishDiagnostics" && item.params.version === 1 && item.params.diagnostics.length > 0));

  server.handle(request(3, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  await new Promise(setImmediate);
  const inferred = { path: uri, offset: 0, length: 3, kind: "inferred-type", isDeclaration: false };
  analyses[1].resolve({ diagnostics: [], symbols: [
    { ...inferred, name: "var", type: "bool", range: { file: fileURLToPath(uri), start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } },
    { ...inferred, name: "var", type: "T", range: { file: fileURLToPath(uri), start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } }
  ] });
  await new Promise(setImmediate);
  assert.strictEqual(messages.find((item) => item.id === 3)!.result.contents.value, "bool var\nT var");
  server.handle(request(4, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  notify(server, "$/cancelRequest", { id: 4 });
  await new Promise(setImmediate);
  assert.strictEqual(messages.find((item) => item.id === 4)!.error!.code, -32800);
  assert.strictEqual(messages.filter((item) => item.id === 4).length, 1);
  server.dispose();
}

async function testDiagnosticsAndRecovery(directory: string) {
  const messages: TestMessage[] = [];
  const analyses: Source[] = [];
  const server = new LanguageServer((message) => messages.push(message as TestMessage), async (document) => {
    analyses.push(document);
    if (document.version === 3 && analyses.filter((item) => item === document).length === 1)
      throw new Error("Compiler timed out");
    return { symbols: [], diagnostics: [{ file: document.fileName, code: "fixture", message: "Checked", range: fixtureRange }] };
  });
  const first = pathToFileURL(path.join(directory, "First.pipe")).href;
  const second = pathToFileURL(path.join(directory, "Second.pipe")).href;
  const awaitAnalysis = (predicate: (params: Publication) => boolean) => new Promise<void>((resolve, reject) => {
    const deadline = Date.now() + 3000;
    const check = () => {
      if (messages.some((message) => predicate(message.params)))
        resolve();
      else if (Date.now() >= deadline)
        reject(new Error("Expected compiler diagnostics were not published"));
      else
        setTimeout(check, 10);
    };
    check();
  });
  const checked = (uri: string, version: number) => (params: Publication) =>
    params?.uri === uri && params.version === version && params.diagnostics?.some((item) => item.code === "fixture");
  try {
    server.handle(request(1, "initialize", {}));
    for (const uri of [first, second])
      notify(server, "textDocument/didOpen", { textDocument: { uri, version: 1, text: "initial" } });
    await Promise.all([awaitAnalysis(checked(first, 1)), awaitAnalysis(checked(second, 1))]);
    messages.length = 0;
    notify(server, "textDocument/didChange", { textDocument: { uri: first, version: 2 },
      contentChanges: [{ text: "x".repeat(MAX_DOCUMENT_BYTES + 1) }] });
    assert.strictEqual(server.documents.has(first), false);
    await awaitAnalysis(checked(second, 1));

    notify(server, "textDocument/didChange", { textDocument: { uri: first, version: 3 },
      contentChanges: [{ text: "restored" }] });
    assert.strictEqual(server.documents.get(first)!.text, "restored");
    assert.strictEqual(await server.analysis(server.documents.get(first)!), null);
    assert((await server.analysis(server.documents.get(first)!))!.diagnostics.length > 0);

    const working = new AbortController();
    let release!: () => void;
    const active = server.scheduleAnalysis(server.documents.get(first)!, working.signal,
      () => new Promise<never[]>((resolve) => { release = () => resolve([]); }));
    const waiting = new AbortController();
    const queued = server.scheduleAnalysis(server.documents.get(second)!, waiting.signal, () => assert.fail("Cancelled work ran"));
    waiting.abort();
    assert.strictEqual(await queued, null);
    assert.strictEqual(server.queued.size, 0);
    release();
    await active;
  } finally {
    server.dispose();
  }
}

async function testStdioServer() {
  const child = spawn(process.execPath, [path.join(__dirname, "language-server.js"), "--stdio"], { stdio: ["pipe", "pipe", "pipe"] });
  const messages: TestMessage[] = [];
  const timer = setTimeout(() => child.kill(), 5000);
  const reader = new MessageReader((message) => {
    messages.push(message as TestMessage);
    if (message.id === 1) writeMessage(child.stdin, request(2, "shutdown", null));
    if (message.id === 2) writeMessage(child.stdin, { jsonrpc: "2.0", method: "exit" });
  }, (error) => { throw error; });
  child.stdout.on("data", (chunk) => reader.push(chunk));
  writeMessage(child.stdin, request(1, "initialize", { capabilities: {} }));
  const code = await new Promise((resolve) => child.on("exit", resolve));
  clearTimeout(timer);
  assert.strictEqual(code, 0);
  assert.strictEqual(messages.length, 2);
}

async function testDependencyDiagnosticsAndCancelledWaiters(directory: string) {
  const messages: TestMessage[] = [];
  let finish!: (value: Analysis) => void;
  const server = new LanguageServer((message) => messages.push(message as TestMessage),
    () => new Promise((resolve) => { finish = resolve; }));
  const uri = pathToFileURL(path.join(directory, "Entry.pipe")).href;
  const file = path.join(directory, "Closed.pipe");
  const range = { start: { line: 2, character: 4 }, end: { line: 2, character: 9 } };
  try {
    server.handle(request(1, "initialize", {}));
    notify(server, "textDocument/didOpen", { textDocument: { uri, version: 1, text: "entry" } });
    const document = server.documents.get(uri)!;
    const analysis = server.analysis(document);
    for (let id = 2; id < 66; ++id) {
      server.handle(request(id, "textDocument/hover", { textDocument: { uri }, position: range.start }));
      notify(server, "$/cancelRequest", { id });
    }
    assert.strictEqual(server.pending.size, 0);
    server.handle(request(66, "textDocument/hover", { textDocument: { uri }, position: range.start }));
    assert.strictEqual(messages.at(-1)!.error?.code, -32000);

    await new Promise(setImmediate);
    finish({ symbols: [], diagnostics: [{ file, range, code: "PLTEST", severity: 1, message: "Missing type" }] });
    await analysis;
    await new Promise(setImmediate);
    assert.strictEqual(server.analysisWaiters, 0);
    const published = messages.find((item) => item.method === "textDocument/publishDiagnostics");
    assert(published);
    assert.strictEqual(published.params.uri, uri);
    const [diagnostic] = published.params.diagnostics;
    assert.match(diagnostic.message, /Closed\.pipe: Missing type/);
    assert.deepStrictEqual(diagnostic.relatedInformation![0].location, { uri: pathToFileURL(file).href, range });
  } finally {
    server.dispose();
  }
}

(async () => {
  const directory = await fs.mkdtemp(path.join(await fs.realpath(os.tmpdir()), "pipelang-lsp-tests-"));
  try {
    await testProtocol();
    await testSources(directory);
    await testCompilerContract(directory);
    await testDocumentationOutputFallback(directory);
    await testDiscoveryDeadline(directory);
    await testCompilerDeadline(directory);
    await testCompilerCancellationWaitsForClose(directory);
    testCompletedChangeBatch();
    await testSemanticConversion();
    testDocumentedSignatures(directory);
    await testServer();
    await testDiagnosticsAndRecovery(directory);
    await testDependencyDiagnosticsAndCancelledWaiters(directory);
    await testStdioServer();
    console.log("PipeLang compiler LSP tests passed");
  } finally {
    await fs.rm(directory, { recursive: true, force: true });
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
