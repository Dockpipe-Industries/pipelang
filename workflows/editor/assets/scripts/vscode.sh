#!/usr/bin/env sh
set -eu

proof=$PIPELANG_EDITOR_PROOF
mkdir -p "$HOME" "$proof/profile/User"
"$PIPELANG_EDITOR_NODE" -e '
    const fs = require("node:fs");
    const proof = process.env.PIPELANG_EDITOR_PROOF;
    const settings = {
        "pipelang.modelCompilerPath": process.env.PIPELANG_MODELC,
        "pipelang.sourceRoots": [proof + "/project"],
        "files.autoSave": "off",
        "telemetry.telemetryLevel": "off",
        "update.mode": "none"
    };
    fs.writeFileSync(proof + "/profile/User/settings.json", JSON.stringify(settings));
'
"$PIPELANG_EDITOR_CODE" --user-data-dir="$proof/profile" --extensions-dir="$proof/extensions" \
    --disable-extensions --disable-workspace-trust --disable-gpu --skip-welcome --skip-release-notes \
    --extensionDevelopmentPath="$proof/extension" \
    --extensionTestsPath="$PWD/workflows/editor/assets/scripts/vscode.js" "$proof/project"
test -s "$proof/vscode-result.json"
cat "$proof/vscode-result.json"
