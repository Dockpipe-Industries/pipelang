#!/usr/bin/env sh
set -eu

proof=$PIPELANG_EDITOR_PROOF
editor="$PWD/tooling/vscode-extensions/pipelang-language-support"
cp -R workflows/editor/assets/project "$proof/project"
cd "$editor"
"$PIPELANG_EDITOR_NODE" "$PIPELANG_EDITOR_VSCE" --version
"$PIPELANG_EDITOR_NODE" "$PIPELANG_EDITOR_VSCE" package --no-dependencies --out "$proof/candidate.vsix"
cd "$proof"
unzip -q candidate.vsix 'extension/*'
"$PIPELANG_EDITOR_NODE" -p '"Installed SDK " + require(process.env.PIPELANG_EDITOR_SDK + "/share/pipelang-model/sdk-manifest.json").version'
sha256sum candidate.vsix extension/language-server.js project/*.pipe > candidate.sha256
cat candidate.sha256
"$PIPELANG_EDITOR_NODE" -p '"VSIX " + require("./extension/package.json").version'
