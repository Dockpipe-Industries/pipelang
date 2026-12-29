#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply an installed SDK}
pin=${2:?Supply a manifest digest}
proof=${3:?Supply a fresh absolute proof directory}
shift 3
test "$#" -gt 0
mkdir "$proof"
cd "$proof"
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
llc=$(command -v llc)
digest() {
    sha256sum < "$1" | cut -d' ' -f1
}
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
}
verify
bash "$assets/scripts/stage-checked-consumer.sh" "$sdk" "$proof/input"
project="$proof/input/publisher"
cp "$assets/HostedMonitor.pipe" "$project/src/MonitorApp.pipe"
# Inspect each modified object before the compiler receives it. Never run a fixture.
cat > emission <<'BACKEND'
#!/usr/bin/env bash
set -euo pipefail
if [[ $SYMBOL == renamed_host ]]; then
    sed 's/@monitor_host/@renamed_host/g' | llc "$@" > "$CASE/fixture"
    llvm-nm --defined-only --extern-only --just-symbol-name "$CASE/fixture" > "$CASE/symbols"
else
    sed -e "s/@$SYMBOL(/@unused_test_declaration(/g" \
        -e "s/@pipelang_native_v19_file_write_atomic(/@$SYMBOL(/g" | llc "$@" > "$CASE/fixture"
    llvm-nm --undefined-only --just-symbol-name "$CASE/fixture" > "$CASE/symbols"
fi
grep -Eq "^_?$SYMBOL$" "$CASE/symbols"
cat "$CASE/fixture"
BACKEND
chmod +x emission
mode=(--host-symbol monitor_host)
compile() {
    local backend=$1
    shift
    "$compiler" --project-root "$project" --project-entry MonitorApp.pipe \
        --entry MonitorConsumer.Entry.Qualify --source-libraries "$project/.pipelang/references.json" \
        --target "$target" --target-description "$description" --target-description-sha256 "$(digest "$description")" \
        --profile "$profile" --llc "$backend" --output "$PWD/$artifact" --require-package-effects-coverage \
        "${mode[@]}" "$@"
}
for target in "$@"; do
    artifact=consumer.o
    if [[ $target == windows-* ]]; then
        artifact=consumer.obj
    fi
    mkdir "$proof/$target"
    description=$proof/$target/object.json
    "$compiler" --describe-target --target "$target" --target-capabilities filesystem > "$description"
    for profile in debug release; do
        mkdir "$proof/$target/$profile"
        cd "$proof/$target/$profile"
        compile "$llc" --print-package-target-lock > reference.lock
        llvm-nm --extern-only "$artifact" > reference.symbols
        cp "$artifact" previous
        lock=(--package-target-lock "$PWD/reference.lock" --package-target-lock-sha256 "$(digest reference.lock)")
        jq -e '.protocol=="pipelang.package-target-lock.v5" and .object_mode=="hosted" and
            .host_interface.symbol=="monitor_host" and .full_effects_coverage' reference.lock >/dev/null
        compile "$llc" "${lock[@]}"
        cmp "$artifact" previous
        for change in symbol snapshot methods constructor composition references tasks; do
            mode=(--host-symbol monitor_host)
            case "$change" in
                symbol) mode=(--host-symbol other_host) ;;
                snapshot) mode+=(--host-snapshot) ;;
                methods) mode+=(--host-method Portable) ;;
                constructor) mode+=(--host-constructor "(int)") ;;
                composition) mode+=(--host-object-references --host-composition Other) ;;
                references) mode+=(--host-object-references) ;;
                tasks) mode+=(--host-multiple-tasks) ;;
            esac
            status=0
            compile "$llc" "${lock[@]}" > "$change.stdout" 2>"$change.log" || status=$?
            test "$status" = 1
            test ! -s "$change.stdout"
            grep -Fq 'package target lock does not match' "$change.log"
            cmp "$artifact" previous
            echo "$target $profile $change" >> "$proof/lock-refusals"
        done
        mode=(--host-symbol monitor_host)
        for symbol in pipelang_native_v19_process_run pipelang_native_v19_file_read malloc \
                      pipelang_native_v19_allocate_receiver pipelang_dependency_v1_fixture renamed_host; do
            export CASE=$PWD/$symbol SYMBOL=$symbol
            mkdir "$CASE"
            status=0
            compile "$proof/emission" "${lock[@]}" > "$CASE/stdout" 2> "$CASE/log" || status=$?
            test "$status" = 1
            test ! -s "$CASE/stdout"
            reason="target $target package object has undeclared external symbol: $symbol"
            if [[ $symbol == renamed_host ]]; then
                reason='package object has no hosted entry: monitor_host'
            fi
            grep -Fxq "pipelang-objectc: $reason" "$CASE/log"
            cmp "$artifact" previous
            echo "$target $profile $symbol refused"
        done
    done
done
verify
