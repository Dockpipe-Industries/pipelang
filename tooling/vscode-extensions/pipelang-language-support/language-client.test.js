// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
const assert = require("assert");
const { LanguageClient } = require("./language-client");

(async () => {
  const errors = [];
  const client = new LanguageClient({}, () => {}, (error) => errors.push(error));
  try {
    await client.ready;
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
