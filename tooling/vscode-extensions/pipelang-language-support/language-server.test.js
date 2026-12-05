// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const assert = require("assert");
const fs = require("fs/promises");
const os = require("os");
const path = require("path");
const { PassThrough } = require("stream");
const { pathToFileURL } = require("url");
const { spawn } = require("child_process");
const { MessageReader, writeMessage } = require("./protocol");
const { LanguageServer, compile, normalizeAnalysis } = require("./language-server");
const { collectSources, sourcePosition } = require("./source-project");
const navigation = require("./semantic-navigation");

function request(id, method, params) {
  return { jsonrpc: "2.0", id, method, params };
}

function notify(server, method, params) {
  server.handle({ jsonrpc: "2.0", method, params });
}

async function testProtocol() {
  const stream = new PassThrough();
  const received = [];
  const failures = [];
  const reader = new MessageReader((message) => received.push(message), (error) => failures.push(error));
  stream.on("data", (chunk) => {
    for (const byte of chunk) reader.push(Buffer.from([byte]));
  });
  writeMessage(stream, request(1, "hello", { text: "😀" }));
  writeMessage(stream, request(2, "hello", {}));
  assert.strictEqual(received.length, 2);
  assert.strictEqual(received[0].params.text, "😀");
  assert.strictEqual(failures.length, 0);

  for (const malformed of ["Content-Length: 4194305\r\n\r\n", "Content-Length: 10\r\nContent-Length: 10\r\n\r\n", "X".repeat(8192)]) {
    const errors = [];
    new MessageReader(() => assert.fail("Invalid frame accepted"), (error) => errors.push(error)).push(Buffer.from(malformed));
    assert.strictEqual(errors.length, 1);
  }
}

async function testCompilerContract(directory) {
  const document = { fileName: path.join(directory, "Main.pipe"), text: 'module Example; public Class Demo { int Get() { var value = 42; return value; } }' };
  const controller = new AbortController();
  let called = false;
  const execute = (binary, args, settings, callback) => {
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
  };
  const result = await compile(document, { executablePath: "selected-modelc", sourceRoots: [], timeoutMs: 5000, maxOutputBytes: 4194304 }, controller.signal, execute);
  assert(called);
  assert.strictEqual(result.symbols[0].type, "int");
  assert.strictEqual(result.symbols[0].range.file, document.fileName);
  assert.strictEqual(result.symbols[0].range.start.character, document.text.indexOf("var"));
  await assert.rejects(compile(document, { sourceRoots: [] }, controller.signal,
    (_binary, _args, _settings, callback) => {
      queueMicrotask(() => callback(null, '{"schema":1,"diagnostics":[]}'));
      return { stdin: { on() {}, end() {} } };
    }), /does not support/);
}

async function testSources(directory) {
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
  assert(sources.find((item) => item.path === document.fileName).source.includes("Unsaved"));
  assert(sources.some((item) => item.path.endsWith("Unused.pipe")));
  assert.strictEqual((await collectSources(document, [])).length, 1);
  if (process.platform !== "win32") {
    await fs.symlink(root, path.join(root, "link"));
    await assert.rejects(collectSources(document, [root]), /symbolic links/);
    await fs.unlink(path.join(root, "link"));
  }
}

async function testSemanticConversion() {
  const text = 'module A; // 😀\nvar value = 2;';
  const byteOffset = Buffer.byteLength(text.slice(0, text.indexOf("var")), "utf8");
  const result = normalizeAnalysis({ protocol: "pipelang.native-model-analysis.v1", diagnostics: [], symbols: [
    { name: "var", type: "int", offset: byteOffset, length: 3, path: "sources/0.pipe", scope_start: byteOffset, scope_end: byteOffset + 14 },
    { name: "value", type: "int", offset: byteOffset + 4, length: 5, path: "sources/0.pipe", declaration: true }
  ] }, [{ path: "sources/0.pipe", fileName: "/tmp/A.pipe", name: "A", source: text }], { fileName: "/tmp/A.pipe" });
  assert.deepStrictEqual(result.symbols[0].range.start, { line: 1, character: 0 });
  assert.deepStrictEqual(result.symbols[1].definition.start, { line: 1, character: 4 });
}

function testDocumentedSignatures(directory) {
  const file = path.join(directory, "A.pipe");
  const point = (character) => ({ line: 0, character });
  const range = { file, start: point(2), end: point(6) };
  const call = {
    range, callable: "checked-add", openParen: point(6), closeParen: point(14),
    argumentStarts: [point(7), point(9)],
    signature: {
      kind: "method", name: "Add", qualified_name: "Example.Utility.Add", return_type: "int",
      parameters: [{ name: "left", type: "int" }, { name: "right", type: "int" }]
    },
    documentation: {
      summary: "Add *two* numbers.",
      parameters: { right: "Value to add" },
      returns: "The sum",
      references: [{ label: "Example.Utility", target: { file, start: point(2) } }]
    }
  };
  const result = { calls: [call], symbols: [] };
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
  const other = { ...call, callable: "another-checked-overload", definition: { path: "A.pipe", offset: 8 } };
  assert.strictEqual(navigation.signatureHelp({ ...result, calls: [call, other] }, file, point(9)), null);
}

async function testServer() {
  const messages = [];
  const analyses = [];
  const server = new LanguageServer((message) => messages.push(message), (_document, _settings, signal) => new Promise((resolve) => analyses.push({ resolve, signal })));
  server.handle(request(1, "initialize", {}));
  assert.strictEqual(messages[0].result.capabilities.positionEncoding, "utf-16");
  const uri = pathToFileURL(path.join(os.tmpdir(), "Example.pipe")).toString();
  notify(server, "textDocument/didOpen", { textDocument: { uri, version: 1, text: "var value = 2;" } });
  server.handle(request(2, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  await new Promise(setImmediate);
  notify(server, "textDocument/didChange", { textDocument: { uri, version: 2 }, contentChanges: [{ text: "var value = true;" }] });
  assert(analyses[0].signal.aborted);
  assert.strictEqual(messages.find((item) => item.id === 2).error.code, -32801);
  analyses[0].resolve({ diagnostics: [], symbols: [] });
  await Promise.resolve();
  assert(!messages.some((item) => item.method === "textDocument/publishDiagnostics" && item.params.version === 1 && item.params.diagnostics.length > 0));

  server.handle(request(3, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  await new Promise(setImmediate);
  analyses[1].resolve({ diagnostics: [], symbols: [
    { name: "var", type: "bool", range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } },
    { name: "var", type: "T", range: { start: { line: 0, character: 0 }, end: { line: 0, character: 3 } } }
  ] });
  await new Promise(setImmediate);
  assert.strictEqual(messages.find((item) => item.id === 3).result.contents.value, "bool var\nT var");
  server.handle(request(4, "textDocument/hover", { textDocument: { uri }, position: { line: 0, character: 1 } }));
  notify(server, "$/cancelRequest", { id: 4 });
  await new Promise(setImmediate);
  assert.strictEqual(messages.find((item) => item.id === 4).error.code, -32800);
  assert.strictEqual(messages.filter((item) => item.id === 4).length, 1);
  server.dispose();
}

async function testStdioServer() {
  const child = spawn(process.execPath, [path.join(__dirname, "language-server.js"), "--stdio"], { stdio: ["pipe", "pipe", "pipe"] });
  const messages = [];
  const timer = setTimeout(() => child.kill(), 5000);
  const reader = new MessageReader((message) => {
    messages.push(message);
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

(async () => {
  const directory = await fs.mkdtemp(path.join(os.tmpdir(), "pipelang-lsp-tests-"));
  try {
    await testProtocol();
    await testSources(directory);
    await testCompilerContract(directory);
    await testSemanticConversion();
    testDocumentedSignatures(directory);
    await testServer();
    await testStdioServer();
    console.log("PipeLang compiler LSP tests passed");
  } finally {
    await fs.rm(directory, { recursive: true, force: true });
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
