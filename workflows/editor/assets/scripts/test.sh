#!/usr/bin/env sh
set -eu

: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the completed build proof}"
: "${PIPELANG_EDITOR_PROOF:?Select a fresh absolute editor proof path}"
: "${PIPELANG_EDITOR_NODE:?Select an absolute Node executable}"
proof=$PIPELANG_EDITOR_PROOF
node=$PIPELANG_EDITOR_NODE
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
runner="$sdk/bin/pipelang-contained"
editor="$PWD/tooling/vscode-extensions/pipelang-language-support"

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

: "${CONTAINED_JOB_SLICE:?Editor tests require aggregate containment}"
mkdir "$proof/units"
unit() {
    name=$1
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 75 -- \
        /usr/bin/env TMPDIR="$proof" "$@"
}

manifest="$sdk/share/pipelang-model/sdk-manifest.json"
manifest_hash=$(sha256sum "$manifest")
unit 00-sdk "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "${manifest_hash%% *}"
unit 01-node "$node" --version
unit 02-extension "$node" "$editor/extension.test.js"
unit 03-extension-lifecycle "$node" "$editor/extension-lifecycle.test.js"
unit 04-language-client "$node" "$editor/language-client.test.js"
unit 05-language-server "$node" "$editor/language-server.test.js"
unit 06-installed-sdk /usr/bin/env PIPELANG_MODELC="$sdk/bin/pipelang-modelc" \
    PIPELANG_EDITOR_SDK="$sdk" "$node" "$editor/language-server.real.test.js"
