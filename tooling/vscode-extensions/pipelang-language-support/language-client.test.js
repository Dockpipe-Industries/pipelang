// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const assert = require("assert");
const { EventEmitter } = require("events");
const { PassThrough } = require("stream");
const { LanguageClient } = require("./language-client");
const { MAX_FRAME_BYTES } = require("./protocol");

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
    console.log("PipeLang actual client/server startup, cancellation and disposal passed");
  } finally {
    client.dispose();
  }
})().catch((error) => { console.error(error); process.exitCode = 1; });
