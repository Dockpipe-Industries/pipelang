// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
import assert = require("node:assert/strict");
import fs = require("node:fs/promises");
import path = require("node:path");
import { setTimeout as delay } from "node:timers/promises";
import vscode = require("vscode");

async function waitFor(description: string, predicate: () => boolean) {
  for (let attempt = 0; attempt < 200; ++attempt) {
    if (predicate())
      return;
    await delay(50);
  }
  assert.fail(`Timed out waiting for ${description}`);
}

/** Exercise the extracted VSIX in a temporary VS Code extension host. */
export async function run() {
  const proof = process.env.PIPELANG_EDITOR_PROOF;
  assert(proof);
  const project = path.join(proof, "project");
  const extension = vscode.extensions.getExtension("dockpipe.pipelang-language-support");
  assert(extension);
  assert.equal(extension.extensionPath, path.join(proof, "extension"));
  assert(vscode.workspace.isTrusted);
  await extension.activate();

  const file = path.join(project, "App.pipe");
  const original = await fs.readFile(file, "utf8");
  const document = await vscode.workspace.openTextDocument(file);
  const editor = await vscode.window.showTextDocument(document);
  const diagnostics = () => vscode.languages.getDiagnostics(document.uri);

  async function checkDefinition() {
    const locations = await vscode.commands.executeCommand<vscode.Location[]>(
      "vscode.executeDefinitionProvider", document.uri, new vscode.Position(4, 33)
    );
    assert.equal(locations.length, 1);
    assert.equal(locations[0].uri.fsPath, path.join(project, "Utility.pipe"));
    assert(locations[0].range.start.isEqual(new vscode.Position(3, 27)));
  }

  async function replace(previous: string, replacement: string) {
    const start = document.lineAt(4).text.indexOf(previous);
    assert(start >= 0);
    const range = new vscode.Range(4, start, 4, start + previous.length);
    assert(await editor.edit((builder) => builder.replace(range, replacement)));
    assert(document.isDirty);
    assert.equal(await fs.readFile(file, "utf8"), original);
  }

  await checkDefinition();
  assert.equal(diagnostics().length, 0);
  await replace("Utility.Read()", '"wrong"');
  await waitFor("type error", () => diagnostics().some((item) =>
    item.range.start.line === 4 && item.severity === vscode.DiagnosticSeverity.Error));
  await replace('"wrong"', "Utility.Read()");
  await checkDefinition();
  await waitFor("diagnostic clearance", () => diagnostics().length === 0);

  const candidate: typeof import("./extension") = require(path.join(extension.extensionPath, "extension.js"));
  const exits = await candidate.deactivate();
  assert.deepEqual(exits, [{ code: 0, signal: null }]);
  const result = { vscode: vscode.version, extension: extension.packageJSON.version, exits };
  await fs.writeFile(path.join(proof, "vscode-result.json"), JSON.stringify(result) + "\n");
}
