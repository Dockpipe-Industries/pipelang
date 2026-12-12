#!/usr/bin/env sh
set -eu

proof=$PIPELANG_EDITOR_PROOF
editor="$proof/editor"
cp -R workflows/editor/assets/project "$proof/project"
cd "$editor"
# Package only the already checked build. Do not run npm inside the contained VSIX unit.
"$PIPELANG_EDITOR_NODE" -e '
    const fs = require("node:fs");
    const manifest = require("./package.json");
    delete manifest.scripts;
    delete manifest.devDependencies;
    fs.writeFileSync("package.json", JSON.stringify(manifest, null, 2) + "\n");
'
"$PIPELANG_EDITOR_NODE" "$PIPELANG_EDITOR_VSCE" --version
"$PIPELANG_EDITOR_NODE" "$PIPELANG_EDITOR_VSCE" package --no-dependencies --out "$proof/candidate.vsix"
cd "$proof"
unzip -q candidate.vsix 'extension/*'
"$PIPELANG_EDITOR_NODE" -p '"Installed SDK " + require(process.env.PIPELANG_EDITOR_SDK + "/share/pipelang-model/sdk-manifest.json").version'
sha256sum candidate.vsix extension/language-server.js project/*.pipe > candidate.sha256
cat candidate.sha256
"$PIPELANG_EDITOR_NODE" -p '"VSIX " + require("./extension/package.json").version'
