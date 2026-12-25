#!/usr/bin/env sh
set -eu
. "$(dirname "$0")/../../../build/assets/scripts/platform.sh"

: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the completed build proof}"
: "${PIPELANG_EDITOR_PROOF:?Select a fresh absolute editor proof path}"
: "${PIPELANG_EDITOR_NODE:?Select an absolute Node executable}"
proof=$PIPELANG_EDITOR_PROOF
node=$PIPELANG_EDITOR_NODE
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
runner="$sdk/bin/pipelang-contained"
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    runner="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build/containedexec/pipelang-contained"
fi
source="$PWD/tooling/vscode-extensions/pipelang-language-support"
editor="$proof/editor"

for selected in "$proof" "$node" "$sdk"; do
    case "$selected" in
        /*) ;;
        *) echo 'Editor proof paths must be absolute' >&2; exit 1 ;;
    esac
done
case "$proof/" in
    "$PWD/"*) echo 'Editor proof must be outside the source tree' >&2; exit 1 ;;
esac
test -x "$node"

if [ "${1:-}" != --inside ]; then
    mkdir "$proof"
    if ! "$runner" job --output "$proof/job" --estate "$proof" --timeout 180 -- \
        /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_EDITOR_PROOF="$proof" PIPELANG_EDITOR_NODE="$node" \
        PIPELANG_EDITOR_VSCE="${PIPELANG_EDITOR_VSCE:-}" PIPELANG_EDITOR_NVIM="${PIPELANG_EDITOR_NVIM:-}" \
        PIPELANG_EDITOR_MANIFEST_SHA256="${PIPELANG_EDITOR_MANIFEST_SHA256:-}" \
        PIPELANG_EDITOR_CODE="${PIPELANG_EDITOR_CODE:-}" DISPLAY="${DISPLAY:-}" XAUTHORITY="${XAUTHORITY:-}" \
        /bin/sh "$0" --inside; then
        for output in "$proof"/job.output "$proof"/units/*.output; do
            if [ -f "$output" ]; then
                tail -n 80 "$output" >&2
            fi
        done
        exit 1
    fi
    cat "$proof"/units/*.output
    exit
fi

if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    : "${PIPELANG_MACOS_COORDINATOR:?Editor tests require a macOS coordinator}"
else
    : "${CONTAINED_JOB_SLICE:?Editor tests require aggregate containment}"
fi
mkdir "$proof/units"
unit() {
    name=$1
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 75 -- \
        /usr/bin/env TMPDIR="$proof" "$@"
}

manifest="$sdk/share/pipelang-model/sdk-manifest.json"
manifest_hash=$(sha256sum "$manifest")
if [ -n "$PIPELANG_EDITOR_VSCE$PIPELANG_EDITOR_NVIM$PIPELANG_EDITOR_CODE$PIPELANG_EDITOR_MANIFEST_SHA256" ]; then
    : "${PIPELANG_EDITOR_MANIFEST_SHA256:?Pin the installed SDK manifest for candidate checks}"
    test "${manifest_hash%% *}" = "$PIPELANG_EDITOR_MANIFEST_SHA256"
    sha256sum "$manifest" "$sdk/bin/pipelang-modelc"
fi
unit 00-sdk "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "${manifest_hash%% *}"
unit 01-node "$node" --version
mkdir "$editor"
(
    cd "$source"
    cp -R package.json README.md LICENSE CHANGELOG.md images snippets syntaxes docs language-configuration.json "$editor/"
)
unit 01-typescript "$node" "$source/node_modules/typescript/bin/tsc" --project "$source/tsconfig.json" --outDir "$editor"
unit 02-extension "$node" "$editor/extension.test.js"
unit 03-extension-lifecycle "$node" "$editor/extension-lifecycle.test.js"
unit 04-language-client "$node" "$editor/language-client.test.js"
unit 05-language-server "$node" "$editor/language-server.test.js"
unit 06-installed-sdk /usr/bin/env PIPELANG_MODELC="$sdk/bin/pipelang-modelc" \
    PIPELANG_EDITOR_SDK="$sdk" "$node" "$editor/language-server.real.test.js"

if [ -n "$PIPELANG_EDITOR_MANIFEST_SHA256" ]; then
    test -f "${PIPELANG_EDITOR_VSCE:?Select the vsce entry script}"
    test -x "${PIPELANG_EDITOR_NVIM:?Select the Neovim executable}"
    scripts="$PWD/workflows/editor/assets/scripts"
    unit 07-package /usr/bin/env PIPELANG_EDITOR_PROOF="$proof" PIPELANG_EDITOR_NODE="$node" \
        PIPELANG_EDITOR_VSCE="$PIPELANG_EDITOR_VSCE" PIPELANG_EDITOR_SDK="$sdk" /bin/sh "$scripts/package.sh"
    unit 08-neovim /usr/bin/env PIPELANG_EDITOR_PROOF="$proof" PIPELANG_EDITOR_NODE="$node" \
        PIPELANG_MODELC="$sdk/bin/pipelang-modelc" \
        XDG_STATE_HOME="$proof/state" XDG_CACHE_HOME="$proof/cache" \
        "$PIPELANG_EDITOR_NVIM" --clean --headless -l "$scripts/neovim.lua"
    if [ -n "$PIPELANG_EDITOR_CODE" ]; then
        unit 09-vscode /usr/bin/env PIPELANG_EDITOR_PROOF="$proof" PIPELANG_MODELC="$sdk/bin/pipelang-modelc" \
            PIPELANG_EDITOR_CODE="$PIPELANG_EDITOR_CODE" PIPELANG_EDITOR_NODE="$node" \
            DISPLAY="$DISPLAY" XAUTHORITY="$XAUTHORITY" HOME="$proof/home" \
            XDG_CONFIG_HOME="$proof/config" XDG_CACHE_HOME="$proof/cache" XDG_STATE_HOME="$proof/state" \
            /bin/sh "$scripts/vscode.sh"
    fi
    (cd "$proof" && sha256sum -c candidate.sha256)
fi
