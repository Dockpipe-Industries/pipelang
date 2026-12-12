// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert = require("assert");
import { EventEmitter } from "events";
import { PassThrough } from "stream";
import { LanguageClient } from "./language-client";
import { MAX_FRAME_BYTES, MessageReader, writeMessage } from "./protocol";

async function testUnresponsiveShutdown() {
  const child = new EventEmitter() as import("child_process").ChildProcessWithoutNullStreams;
  const output = new PassThrough();
  child.stdout = output;
  child.stderr = new PassThrough();
  child.stdin = new PassThrough();
  child.kill = (signal) => child.emit("close", null, signal);
  const methods: (string | undefined)[] = [];
  const reader = new MessageReader((message) => {
    methods.push(message.method);
    if (message.method === "initialize")
      writeMessage(output, { jsonrpc: "2.0", id: message.id, result: { capabilities: {} } });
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
  const process = new EventEmitter() as import('child_process').ChildProcessWithoutNullStreams;
  process.stdout = new PassThrough();
  process.stderr = new PassThrough();
  process.stdin = new PassThrough();
  process.kill = () => true;
  const client = new LanguageClient({}, () => {}, () => {}, () => process);
  process.emit("exit", 1);
  await assert.rejects(client.ready, /did not acknowledge initialization/);
}

(async () => {
  const errors: Error[] = [];
  const client = new LanguageClient({}, () => {}, (error) => errors.push(error));
  try {
    await testFailedStartup();
    await testUnresponsiveShutdown();
    await client.ready;
    assert.deepStrictEqual(await client.request("workspace/symbol", { query: "" }), []);
    assert.strictEqual(client.notify("textDocument/didOpen", { text: "x".repeat(MAX_FRAME_BYTES) }), false);
    assert.deepStrictEqual(await client.request("workspace/symbol", { query: "" }), []);
    assert.strictEqual(await client.request("textDocument/hover", { textDocument: { uri: "file:///missing.pipe" }, position: { line: 0, character: 0 } }), null);
    let cancel!: () => void;
    const token = { isCancellationRequested: false, onCancellationRequested(callback: (event: unknown) => void) {
      cancel = () => callback(undefined);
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
