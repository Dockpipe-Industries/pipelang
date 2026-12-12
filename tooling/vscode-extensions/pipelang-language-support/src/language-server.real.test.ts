// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
// Run inside the owning native containment lane with PIPELANG_MODELC set.
import type { Envelope, Results, RequestId } from "./messages";
import type { Diagnostic } from "vscode-languageserver-types";
import assert = require("assert");
import fs = require("fs/promises");
import path = require("path");
import os = require("os");
import { spawn } from "child_process";
import { createHash } from "crypto";
import { pathToFileURL } from "url";
import { MessageReader, writeMessage } from "./protocol";

interface LibraryManifest {
  version: string;
  source_root: string;
  sources: { path: string; sha256: string }[];
}

function assertLibrary(value: unknown): asserts value is LibraryManifest {
  assert(value && typeof value === "object");
  assert("version" in value && typeof value.version === "string");
  assert("source_root" in value && typeof value.source_root === "string");
  assert("sources" in value && Array.isArray(value.sources));
  for (const source of value.sources) {
    assert(typeof source.path === "string");
    assert(typeof source.sha256 === "string");
  }
}

async function main() {
  const compiler = process.env.PIPELANG_MODELC;
  assert(compiler && path.isAbsolute(compiler), "PIPELANG_MODELC must select an absolute native compiler");
  const installedSdk = process.env.PIPELANG_EDITOR_SDK;
  const sourceRoots = [];
  if (installedSdk) {
    assert(path.isAbsolute(installedSdk), "PIPELANG_EDITOR_SDK must select an absolute installed SDK");
    const testingLibrary = path.join(installedSdk, "share", "pipelang-model", "libraries", "testing");
    const manifest = await fs.readFile(path.join(testingLibrary, "library.json"), "utf8");
    assert.strictEqual(createHash("sha256").update(manifest).digest("hex"),
      "c293c56368ec4640f780a6e1e4817c5ef4da1c63a3094480221308bdba69a120");
    const library = JSON.parse(manifest);
    assertLibrary(library);
    assert.strictEqual(library.version, "0.1.0");
    const librarySource = path.join(testingLibrary, library.source_root);
    for (const source of library.sources) {
      const bytes = await fs.readFile(path.join(librarySource, source.path));
      assert.strictEqual(createHash("sha256").update(bytes).digest("hex"), source.sha256, source.path);
    }
    sourceRoots.push(librarySource);
  }

  const directory = await fs.mkdtemp(path.join(await fs.realpath(os.tmpdir()), "pipelang-real-lsp-"));
  sourceRoots.push(directory);
  const child = spawn(process.execPath, [path.join(__dirname, "language-server.js"), "--stdio"], { stdio: ["pipe", "pipe", "pipe"] });
  const timer = setTimeout(() => child.kill(), 60000);
  const pending = new Map<RequestId, { resolve(value: unknown): void; reject(error: Error): void }>();
  const notifications: (Envelope & { params: { version?: number; uri: string; diagnostics: Diagnostic[] } })[] = [];
  let nextId = 0;
  let stderr = "";
  child.stderr.on("data", (chunk) => { stderr += chunk.toString("utf8"); });
  const reader = new MessageReader<typeof notifications[number]>((message) => {
    if (message.id !== undefined) {
      const waiter = pending.get(message.id);
      pending.delete(message.id);
      if (message.error) waiter?.reject(Object.assign(new Error(message.error.message), message.error));
      else waiter?.resolve(message.result);
    } else {
      notifications.push(message);
    }
  }, (error) => { throw error; });
  child.stdout.on("data", (chunk) => reader.push(chunk));
  child.on("exit", (code) => {
    for (const waiter of pending.values()) waiter.reject(new Error(`Language server exited ${code}: ${stderr}`));
  });
  const send = (method: string, params?: object) => writeMessage(child.stdin, { jsonrpc: "2.0", method, params });
  const request = <K extends keyof Results>(method: K, params: object | null) => {
    const id = ++nextId;
    const result = new Promise<Results[K]>((resolve, reject) => {
      pending.set(id, { resolve: (value) => resolve(value as Results[K]), reject });
    });
    writeMessage(child.stdin, { jsonrpc: "2.0", id, method, params });
    return { id, result };
  };
  const call = <K extends keyof Results>(method: K, params: object | null) => request(method, params).result;
  const point = (text: string, marker: string, delta = 0) => {
    const offset = text.indexOf(marker);
    assert(offset >= 0, `Missing fixture marker ${marker}`);
    const lines = text.slice(0, offset + delta).split("\n");
    return { line: lines.length - 1, character: lines[lines.length - 1].length };
  };

  try {
    const libraryFile = path.join(directory, "Utility.pipe");
    const libraryUri = pathToFileURL(libraryFile).href;
    await fs.writeFile(path.join(directory, "Scratch.pipe"), 'module Scratch; public Class Broken { string Value = "unfinished');
    await fs.writeFile(path.join(directory, "BrokenHeader.pipe"), "module Missing.");
    const library = `module Shared;
public Class Utility {
    public static pure int Read() { var count = 2; return count; }
    /// <summary>Adds two integers</summary>
    /// <remarks>See <see cref="Parent"/> for measurements</remarks>
    /// <param name="second">The addend</param>
    /// <returns>The integer sum</returns>
    public static pure int Add(int first, int second) => first + second;
    /// <summary>Combines two strings</summary>
    public static pure string Add(string first, string second) => first + second;
    public static pure int Referenced() => 7;
    /// <summary>See <see cref="Referenced()"/></summary>
    public static pure int WithReference() => Referenced();
}
/// <summary>Base for measurements</summary>
public Class Parent {
    /// <summary>Measures the supplied value</summary>
    public pure int Measure(int input) => input;
}
public Class Child : Parent {}
`;
    await fs.writeFile(libraryFile, library);
    const testingImport = installedSdk ? "import PipeLang.Testing;\n" : "";
    const testingMethod = installedSdk
      ? "    public pure Result<void,TestFailure> Verify(Assertions assertions) => assertions.True(true, \"failure\");\n"
      : "";
    const source = `module Example;
import Shared;
${testingImport}public model Class App {
    /// <summary>Returns the original item</summary>
    private pure T Echo<T>(T item) { var local = item; return local; }
    public pure int ReadParent(Parent receiver) => receiver.Measure(1);
${testingMethod}    public int Run(int input) {
        var unicode = "café 😀"; var count = Echo<int>(Utility.Read() + input);
        var label = Echo<string>("text");
        var arithmetic = Utility.Add(1, input);
        var documented = Utility.Referenced();
        var text = Shared.Utility.Add("prefix", "suffix");
        var inherited = new Child();
        var measured = inherited.Measure(input);
        var instance = new Marker();
        var objectValue = instance.Read();
        var nested = Result<List<int>,string>.Success(List<int>.Empty());
        int? maybe = null;
        var nullable = maybe;
        { var hidden = 2; }
        return count;
    }
}
public source Interface IValue { pure int Read(); }
public Class Marker : IValue { public pure int Read() => 1; }
public Interface Host { Task<Result<int,string>> Read(CancellationToken token); }
public Class AsyncApp {
    private Host host;
    public AsyncApp(Host host) { this.host = host; }
    public async Task<Result<int,string>> Run(CancellationToken token) {
        var result = await host.Read(token);
        return result;
    }
}`;
    const fileName = path.join(directory, "App.pipe");
    const uri = pathToFileURL(fileName).toString();
    // Deliberately different disk bytes prove that unsaved text is authoritative.
    await fs.writeFile(fileName, "module Example; public Class DiskOnly {}");
    const initialized = await call("initialize", { capabilities: {}, initializationOptions: { executablePath: compiler, sourceRoots } });
    assert.strictEqual(initialized.capabilities.textDocumentSync.change, 2);
    send("initialized", {});
    send("textDocument/didOpen", { textDocument: { uri, version: 1, languageId: "pipelang", text: source } });
    const params = (marker: string, delta = 0) => ({ textDocument: { uri }, position: point(source, marker, delta) });
    const inferred = await call("textDocument/hover", params("var count"));
    assert(inferred, JSON.stringify(notifications));
    assert.strictEqual(inferred.contents.value, "int var");
    assert.deepStrictEqual(inferred.range.start, point(source, "var count"));
    assert.strictEqual((await call("textDocument/hover", params("count ="))).contents.value, "int count");
    assert((await call("textDocument/hover", params("var nested"))).contents.value.includes("Result<List<int>,string>"));
    assert.strictEqual((await call("textDocument/hover", params("var nullable"))).contents.value, "int? var");
    assert((await call("textDocument/hover", params("var result"))).contents.value.includes("Result<int,string>"));
    const generic = (await call("textDocument/hover", params("var local"))).contents.value;
    assert(generic.includes("int var") && generic.includes("string var"), generic);
    const referencePoint = params("return count", 7);
    const definition = await call("textDocument/definition", referencePoint);
    assert.strictEqual(definition.uri, uri);
    assert.deepStrictEqual(definition.range.start, point(source, "count ="));
    const references = await call("textDocument/references", { ...referencePoint, context: { includeDeclaration: true } });
    assert.strictEqual(references.length, 2);
    const completion = await call("textDocument/completion", referencePoint);
    assert(completion.some((item) => item.label === "count"));
    assert(!completion.some((item) => item.label === "hidden"));
    const renamed = await call("textDocument/rename", { ...referencePoint, newName: "total" });
    assert.strictEqual(renamed.documentChanges[0].edits.length, 2);
    assert.strictEqual(renamed.documentChanges[0].textDocument.version, 1);
    await assert.rejects(call("textDocument/rename", { ...referencePoint, newName: "return" }), /rejected/);
    assert((await call("textDocument/documentSymbol", { textDocument: { uri } })).some((item) => item.name === "Run"));
    assert((await call("workspace/symbol", { query: "Run" })).length > 0);
    assert((await call("textDocument/semanticTokens/full", { textDocument: { uri } })).data.length > 0);
    assert((await call("textDocument/foldingRange", { textDocument: { uri } })).length > 0);
    assert((await call("textDocument/inlayHint", { textDocument: { uri }, range: { start: { line: 0, character: 0 }, end: { line: 100, character: 0 } } })).some((item) => item.label === ": int"));

    const declaredTypes = await call("textDocument/documentSymbol", { textDocument: { uri } });
    assert(declaredTypes.some((item) => item.name === "Marker" && item.kind === 5));
    assert(declaredTypes.some((item) => item.name === "IValue" && item.kind === 11));
    const workspaceTypes = await call("workspace/symbol", { query: "Utility" });
    assert(workspaceTypes.some((item) => item.name === "Utility" && item.location.uri.endsWith("Utility.pipe")));
    const parameterHints = await call("textDocument/inlayHint", { textDocument: { uri }, range: {
      start: point(source, "Utility.Add(1, input)"), end: point(source, "Utility.Add(1, input)", "Utility.Add(1, input)".length)
    } });
    assert(parameterHints.some((item) => item.kind === 2 && item.label === "first:" &&
      item.position.character === point(source, "Utility.Add(1", "Utility.Add(".length).character));
    assert(parameterHints.some((item) => item.kind === 2 && item.label === "second:"));
    assert(parameterHints.every((item) => item.kind === 2));

    const sourceMethod = params("Utility.Read()", "Utility.".length);
    const methodHover = await call("textDocument/hover", sourceMethod);
    assert.deepStrictEqual(methodHover, {
      contents: { kind: "plaintext", value: "(method) int Shared.Utility.Read()" },
      range: { start: sourceMethod.position, end: point(source, "Utility.Read()", "Utility.Read".length) }
    });
    const staticDefinition = await call("textDocument/definition", sourceMethod);
    assert(staticDefinition?.uri.endsWith("Utility.pipe"), JSON.stringify(staticDefinition));
    const methodReferences = await call("textDocument/references", { ...sourceMethod, context: { includeDeclaration: true } });
    assert.strictEqual(methodReferences.length, 2, JSON.stringify(methodReferences));
    const methodRename = await call("textDocument/rename", { ...sourceMethod, newName: "Fetch" });
    assert.strictEqual(methodRename.documentChanges.length, 2, JSON.stringify(methodRename));
    assert.strictEqual(await call("textDocument/rename", {
      ...params("Utility.Referenced()", "Utility.".length), newName: "Renamed"
    }), null);
    await fs.writeFile(libraryFile, "\n" + library);
    await assert.rejects(call("textDocument/rename", { ...sourceMethod, newName: "Fetch" }), /changed on disk/);
    await fs.writeFile(libraryFile, library);
    assert.strictEqual(await call("textDocument/prepareRename", params("Utility.Read()", "Utility.Read".length)), null);
    const baseType = await call("textDocument/hover", params("Parent receiver"));
    assert.deepStrictEqual(baseType.contents, { kind: "markdown", value: [
      "```pipelang", "Class Shared.Parent", "```", "", "Base for measurements"
    ].join("\n") });
    const referenceTarget = point(library, "Class Parent", "Class ".length);
    const referenceLink = `**See also** — [Parent](${libraryUri}#L${referenceTarget.line + 1},${referenceTarget.character + 1})`;
    const signature = await call("textDocument/signatureHelp", params("Utility.Add(1, input)", "Utility.Add(1,".length));
    assert.deepStrictEqual(signature, { activeSignature: 0, activeParameter: 1, signatures: [{
      label: "int Shared.Utility.Add(int first, int second)",
      documentation: { kind: "markdown",
        value: ["Adds two integers", "See Parent for measurements", "**Returns** — The integer sum", referenceLink].join("\n\n") },
      parameters: [
        { label: "int first" },
        { label: "int second", documentation: { kind: "markdown", value: "The addend" } }
      ]
    }] });
    const textCall = 'Shared.Utility.Add("prefix", "suffix")';
    const textSignature = await call("textDocument/signatureHelp", params(textCall, 'Shared.Utility.Add("prefix",'.length));
    assert.deepStrictEqual(textSignature, { activeSignature: 0, activeParameter: 1, signatures: [
      { label: "string Shared.Utility.Add(string first, string second)",
        documentation: { kind: "markdown", value: "Combines two strings" },
        parameters: [{ label: "string first" }, { label: "string second" }] }
    ] });
    const genericSignature = await call("textDocument/signatureHelp", params("Echo<int>(Utility.Read()", "Echo<int>(".length));
    assert.deepStrictEqual(genericSignature, { activeSignature: 0, activeParameter: 0, signatures: [
      { label: "int Example.App.Echo<int>(int item)",
        documentation: { kind: "markdown", value: "Returns the original item" },
        parameters: [{ label: "int item" }] }
    ] });
    const inheritedCall = params("inherited.Measure(input)", "inherited.".length);
    const inheritedHover = await call("textDocument/hover", inheritedCall);
    assert.deepStrictEqual(inheritedHover.contents, { kind: "markdown", value: [
      "```pipelang", "(method) int Shared.Parent.Measure(int input)", "```", "", "Measures the supplied value"
    ].join("\n") });
    const inheritedDefinition = await call("textDocument/definition", inheritedCall);
    assert.strictEqual(inheritedDefinition.uri, libraryUri);
    assert.deepStrictEqual(inheritedDefinition.range.start, point(library, "Measure(int"));
    if (installedSdk) {
      const installedCall = params("True(true, \"failure\")");
      const installedHover = await call("textDocument/hover", installedCall);
      assert.deepStrictEqual(installedHover.contents, { kind: "markdown", value: [
        "```pipelang", "(method) Result<void,PipeLang.Testing.TestFailure> PipeLang.Testing.Assertions.True(bool actual, string message)", "```",
        "", "Checks that a condition is true\\.", "", "**actual** — The condition to check\\.",
        "", "**message** — The message to report if the condition is false\\.",
        "", "**Returns** — Success for a true condition\\. Otherwise, the assertion failure\\."
      ].join("\n") });
      const installedDefinition = await call("textDocument/definition", installedCall);
      assert.strictEqual(installedDefinition.uri,
        pathToFileURL(path.join(sourceRoots[0], "Assertions.pipe")).href);
    }
    const typeDefinition = await call("textDocument/typeDefinition", params("instance ="));
    assert.deepStrictEqual(typeDefinition?.range.start, point(source, "Class Marker", "Class ".length));
    const implementations = await call("textDocument/implementation", params("IValue { pure int Read", "IValue { pure int ".length));
    assert(implementations.some((item) => item.uri === uri), JSON.stringify(implementations));
    const hierarchy = await call("textDocument/prepareCallHierarchy", sourceMethod);
    assert(hierarchy?.length > 0);
    const incoming = await call("callHierarchy/incomingCalls", { item: hierarchy[0] });
    assert(incoming.some((item) => item.from.name === "Run"), JSON.stringify(incoming));
    const caller = await call("textDocument/prepareCallHierarchy", params("Run(int input)"));
    const outgoing = await call("callHierarchy/outgoingCalls", { item: caller[0] });
    assert(outgoing.some((item) => item.to.name === "Read"), JSON.stringify(outgoing));
    const explicit = await call("textDocument/codeAction", { textDocument: { uri }, range: {
      start: point(source, "var count"), end: point(source, "var count", 3)
    }, context: { diagnostics: [] } });
    assert(explicit.some((action) => action.edit.documentChanges[0].edits[0].newText === "int"), JSON.stringify(explicit));
    const genericExplicit = await call("textDocument/codeAction", { textDocument: { uri }, range: {
      start: point(source, "var local"), end: point(source, "var local", 3)
    }, context: { diagnostics: [] } });
    assert.deepStrictEqual(genericExplicit, []);

    const formattingUri = pathToFileURL(path.join(directory, "Formatting.pipe")).toString();
    const formattingSource = "module Formatting;\npublic model Class Formatted {\npublic pure int Run() {\nvar value = 2;\nreturn value;\n}\n}\n";
    send("textDocument/didOpen", { textDocument: { uri: formattingUri, languageId: "pipelang", version: 1, text: formattingSource } });
    const formatting = await call("textDocument/formatting", { textDocument: { uri: formattingUri }, options: { tabSize: 4, insertSpaces: true } });
    assert(formatting.some((edit) => edit.newText === "        "), JSON.stringify(formatting));
    const rangeFormatting = await call("textDocument/rangeFormatting", { textDocument: { uri: formattingUri }, options: { tabSize: 4, insertSpaces: true }, range: {
      start: { line: 3, character: 0 }, end: { line: 4, character: 0 }
    } });
    assert(rangeFormatting.length > 0 && rangeFormatting.every((edit) => edit.range.start.line === 3), JSON.stringify(rangeFormatting));
    send("textDocument/didClose", { textDocument: { uri: formattingUri } });

    const add = params("Utility.Add(1, input)", "Utility.".length);
    const beforeEdit = await call("textDocument/hover", add);
    assert.deepStrictEqual(beforeEdit.contents, { kind: "markdown", value: [
      "```pipelang", "(method) int Shared.Utility.Add(int first, int second)", "```", "",
      "Adds two integers", "", "See Parent for measurements", "", "**second** — The addend",
      "", "**Returns** — The integer sum", "", referenceLink
    ].join("\n") });
    send("textDocument/didOpen", { textDocument: { uri: libraryUri, version: 1, text: library } });
    const callerWhenTargetIsOpen = await call("callHierarchy/incomingCalls", { item: hierarchy[0] });
    assert(callerWhenTargetIsOpen.some((item) => item.from.name === "Run"));
    const libraryRead = { textDocument: { uri: libraryUri }, position: point(library, "Read()") };
    assert.strictEqual(await call("textDocument/rename", { ...libraryRead, newName: "Fetch" }), null);
    const declaration = await call("textDocument/hover", {
      textDocument: { uri: libraryUri }, position: point(library, "Add(int")
    });
    assert.deepStrictEqual(declaration.contents, beforeEdit.contents);
    const referencePosition = point(library, 'cref="Parent"', 'cref="'.length);
    assert.deepStrictEqual(await call("textDocument/definition", {
      textDocument: { uri: libraryUri }, position: referencePosition
    }), {
      uri: libraryUri,
      range: { start: referenceTarget, end: point(library, "Class Parent", "Class Parent".length) }
    });
    send("textDocument/didChange", { textDocument: { uri: libraryUri, version: 2 },
      contentChanges: [{ text: library.replace("Adds two integers", "Computes an integer sum") }] });
    const edited = await call("textDocument/hover", add);
    assert.deepStrictEqual(edited, {
      ...beforeEdit,
      contents: { ...beforeEdit.contents, value: beforeEdit.contents.value.replace("Adds two integers", "Computes an integer sum") }
    });
    send("textDocument/didChange", { textDocument: { uri: libraryUri, version: 3 },
      contentChanges: [{ text: library.replace('cref="Parent"', 'cref="Unknown"') }] });
    assert.strictEqual(await call("textDocument/definition", {
      textDocument: { uri: libraryUri }, position: referencePosition
    }), null);
    assert(notifications.some((item) => item.method === "textDocument/publishDiagnostics" &&
      item.params.uri === libraryUri && item.params.version === 3 &&
      item.params.diagnostics.some((diagnostic) => diagnostic.code === "PLDOC003")),
    JSON.stringify(notifications));
    assert.deepStrictEqual(await call("textDocument/definition", sourceMethod), staticDefinition);
    assert((await call("textDocument/rename", { ...referencePoint, newName: "total" })).documentChanges.length > 0);

    const target = "Echo<int>(Utility.Read() + input)";
    send("textDocument/didChange", { textDocument: { uri, version: 2 }, contentChanges: [{
      range: { start: point(source, target), end: point(source, target, target.length) }, text: '"wrong"'
    }] });
    assert.strictEqual(await call("textDocument/hover", params("var count")), null);
    assert(notifications.some((item) => item.method === "textDocument/publishDiagnostics" && item.params.version === 2 && item.params.diagnostics.length > 0), JSON.stringify(notifications));
    send("textDocument/didChange", { textDocument: { uri, version: 3 }, contentChanges: [{ text: source }] });
    const cancelled = request("textDocument/hover", params("var count"));
    send("$/cancelRequest", { id: cancelled.id });
    await assert.rejects(cancelled.result, (error: { code: number }) => error.code === -32800);
    assert.strictEqual((await call("textDocument/hover", params("var count"))).contents.value, "int var");
    await call("shutdown", null);
    const exited = new Promise((resolve) => child.on("exit", resolve));
    send("exit");
    assert.strictEqual(await exited, 0);
    console.log("PipeLang real compiler LSP integration passed: checked documentation, overloads, generics, inheritance, " +
      "reference navigation, diagnostics, incremental edits, formatting, rename, cancellation and lifecycle");
    if (installedSdk)
      console.log("Checksum-pinned installed PipeLang.Testing documentation passed");
  } finally {
    clearTimeout(timer);
    child.kill();
    await fs.rm(directory, { recursive: true, force: true });
  }
}

main().catch((error) => { console.error(error); process.exitCode = 1; });
