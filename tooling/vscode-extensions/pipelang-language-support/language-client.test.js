// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const assert = require("assert");
const { EventEmitter } = require("events");
const { PassThrough } = require("stream");
const { LanguageClient } = require("./language-client");
const { MAX_FRAME_BYTES, MessageReader, writeMessage } = require("./protocol");

async function testUnresponsiveShutdown() {
  const child = new EventEmitter();
  child.stdout = new PassThrough();
  child.stderr = new PassThrough();
  child.stdin = new PassThrough();
  child.kill = (signal) => child.emit("close", null, signal);
  const methods = [];
  const reader = new MessageReader((message) => {
    methods.push(message.method);
    if (message.method === "initialize")
      writeMessage(child.stdout, { jsonrpc: "2.0", id: message.id, result: { capabilities: {} } });
  }, assert.fail);
  child.stdin.on("data", (data) => reader.push(data));
  const client = new LanguageClient({}, () => {}, assert.fail, () => child);
  await client.ready;
  const pending = client.request("workspace/symbol", { query: "" });
  const closed = client.dispose();
  assert.strictEqual(await pending, null);
  assert.deepStrictEqual(await closed, { code: null, signal: "SIGKILL" });
  assert.deepStrictEqual(methods, ["initialize", "initialized", "workspace/symbol", "shutdown"]);
}

async function testFailedStartup() {
  const process = new EventEmitter();
  process.stdout = new PassThrough();
  process.stderr = new PassThrough();
  process.stdin = new PassThrough();
  process.kill = () => {};
  const client = new LanguageClient({}, () => {}, () => {}, () => process);
  process.emit("exit", 1);
  await assert.rejects(client.ready, /did not acknowledge initialization/);
}

(async () => {
  const errors = [];
  const client = new LanguageClient({}, () => {}, (error) => errors.push(error));
  try {
    await testFailedStartup();
    await testUnresponsiveShutdown();
    await client.ready;
    assert.deepStrictEqual(await client.request("workspace/symbol", { query: "" }), []);
    assert.strictEqual(client.notify("textDocument/didOpen", { text: "x".repeat(MAX_FRAME_BYTES) }), false);
    assert.deepStrictEqual(await client.request("workspace/symbol", { query: "" }), []);
    assert.strictEqual(await client.request("textDocument/hover", { textDocument: { uri: "file:///missing.pipe" }, position: { line: 0, character: 0 } }), null);
    let cancel;
    const token = { isCancellationRequested: false, onCancellationRequested(callback) {
      cancel = callback;
      return { dispose() {} };
    } };
    const pending = client.request("workspace/symbol", { query: "missing" }, token);
    cancel();
    assert.strictEqual(await pending, null);
    assert.strictEqual(client.pending.size, 0);
    assert.deepStrictEqual(errors, []);
    const closed = client.dispose();
    assert.strictEqual(client.dispose(), closed);
    assert.deepStrictEqual(await closed, { code: 0, signal: null });
    console.log("PipeLang actual client/server startup, cancellation and graceful shutdown passed");
  } finally {
    client.dispose();
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
