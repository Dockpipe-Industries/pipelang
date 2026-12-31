#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply an installed SDK}
pin=${2:?Supply the SDK manifest digest}
target=${3:?Supply a Windows or macOS selector}
proof=${4:?Supply a fresh absolute proof directory}
kit=${5:-}
kitPin=${6:-}
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
llc=$(command -v llc)
case "$target" in
    windows-x64|windows-arm64)
        test -n "$kit" && test -n "$kitPin"
        object=consumer.obj
        ;;
    macos-x64|macos-arm64)
        object=consumer.o
        ;;
    *) exit 2 ;;
esac

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
    if [[ $target == windows-* ]]; then
        "$sdk/bin/pipelang-sdk-tool" verify --prefix "$kit" --manifest "$kit/link-sdk.json" --sha256 "$kitPin"
    fi
}
verify
mkdir "$proof"
cd "$proof"
bash "$assets/scripts/stage-checked-consumer.sh" "$sdk" "$proof/input"
project="$proof/input/publisher"
cp "$assets/MonitorApp.pipe" "$project/src/"
"$compiler" --describe-target --target "$target" --target-capabilities filesystem > object.json
if [[ $target == windows-* ]]; then
    "$compiler" --describe-target --target "$target" --target-capabilities filesystem --link-sdk-sha256 "$kitPin" > link.json
fi

# Change only the controlled backend output. No altered object is executed.
cat > emission <<'BACKEND'
#!/bin/bash
set -euo pipefail
sed -e "s/@$SYMBOL(/@unused_test_declaration(/g" \
    -e "s/@pipelang_native_v19_file_write_atomic(/@$SYMBOL(/g" | llc "$@" > "$CASE/fixture"
llvm-nm --undefined-only --just-symbol-name "$CASE/fixture" > "$CASE/imports"
grep -Eq "^_?$SYMBOL$" "$CASE/imports"
cat "$CASE/fixture"
BACKEND
cat > linker <<'LINKER'
#!/usr/bin/env bash
set -euo pipefail
ld.lld "$@"
test -s dependencies.map
case "$VARIANT" in
    missing) sed -i '/pipelang_native_v19_file_write_atomic/d' dependencies.map ;;
    data)
        sed -i '/pipelang_native_v19_file_write_atomic/d
            s/pipelang_native_v19_entry /pipelang_native_v19_file_write_atomic /' dependencies.map
        ;;
esac
LINKER
chmod +x emission linker

compile() {
    local backend=$1
    shift
    "$compiler" --project-root "$project" --project-entry MonitorApp.pipe \
        --entry MonitorConsumer.Entry.Qualify --source-libraries "$project/.pipelang/references.json" \
        --target "$target" --target-description "$description" --target-description-sha256 "$(digest "$description")" \
        --profile "$profile" --llc "$backend" --output "$PWD/$artifact" --require-package-effects-coverage \
        "${mode[@]}" "$@"
}
establish_reference() {
    export VARIANT=clean
    compile "$llc" --print-package-target-lock > "$artifact.lock"
    cp "$artifact" "$artifact.prior"
    lock=(--package-target-lock "$PWD/$artifact.lock" --package-target-lock-sha256 "$(digest "$artifact.lock")")
}
expect_refusal() {
    local backend=$1 reason=$2 status=0
    export CASE=$PWD/$VARIANT
    mkdir "$CASE"
    compile "$backend" "${lock[@]}" > "$CASE/stdout" 2> "$CASE/log" || status=$?
    test "$status" = 1
    test ! -s "$CASE/stdout"
    grep -Fxq "pipelang-objectc: $reason" "$CASE/log"
    cmp "$artifact" "$artifact.prior"
    echo "$target $profile $VARIANT refused"
}
for profile in debug release; do
    mkdir "$proof/$profile"
    cd "$proof/$profile"
    description=$proof/object.json
    mode=(--runtime)
    artifact=$object
    establish_reference
    for symbol in pipelang_native_v19_process_run pipelang_native_v19_tcp pipelang_native_v19_file_read \
                  malloc pipelang_dependency_v1_fixture; do
        export VARIANT=$symbol SYMBOL=$symbol
        expect_refusal "$proof/emission" "target $target package object has undeclared external symbol: $symbol"
    done
    if [[ $target == windows-* ]]; then
        description=$proof/link.json
        mode=(--executable --link-sdk "$kit" --link-sdk-sha256 "$kitPin" --linker "$proof/linker")
        artifact=app.exe
        establish_reference
        cp app.pdb prior.pdb
        export VARIANT=missing
        expect_refusal "$llc" "missing linked package runtime function: pipelang_native_v19_file_write_atomic"
        cmp app.pdb prior.pdb
        export VARIANT=data
        expect_refusal "$llc" "invalid package runtime function: pipelang_native_v19_file_write_atomic"
        cmp app.pdb prior.pdb
    fi
done
verify
