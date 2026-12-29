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
tool=$sdk/bin/pipelang-sdk-tool
compiler=$sdk/share/pipelang-model/native-application/pipelang-objectc
verify() {
    "$tool" verify --prefix "$sdk" --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
}
digest() {
    sha256sum < "$1" | cut -c1-64
}
verify
mkdir -p fixtures/{scripts,telemetry-package}
cp "$assets/scripts/stage-checked-consumer.sh" fixtures/scripts/
cp "$assets/telemetry-package"/{metadata,pipelang}.json fixtures/telemetry-package/
cp "$assets/numeric-package"/{CheckedConsumer,TelemetryAlarm}.pipe fixtures/
cp "$assets/numeric-package"/{TelemetryMonitor.pipe,monitor.lock.json,monitor.effects.json} fixtures/telemetry-package/
bash fixtures/scripts/stage-checked-consumer.sh "$sdk" "$proof/input"
project=$proof/input/publisher

# Inspect the altered objects without executing them.
cat > emission <<'BACKEND'
#!/usr/bin/env bash
set -euo pipefail
cat >"$CASE/input.ll"
if [[ $KIND == renamed ]]; then
    sed 's/telemetry_next/other_numeric/g' "$CASE/input.ll" | llc "$@" >"$CASE/fixture.o"
else
    cat "$CASE/input.ll" "$CASE/addition.ll" | llc "$@" >"$CASE/fixture.o"
fi
cat "$CASE/fixture.o"
BACKEND
chmod +x emission
for target in "$@"; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --describe-target --target "$target" --target-capabilities none >target.json
    description=$PWD/target.json
    artifact=consumer.o
    if [[ $target == windows-* ]]; then
        artifact=consumer.obj
    fi
    for profile in debug release; do
        mkdir "$profile"
        cd "$profile"
        args=(--target "$target" --target-description "$description" --target-description-sha256 "$(digest "$description")"
              --project-root "$project" --project-entry CheckedConsumer.pipe --entry CheckedConsumer.Decoder.Next
              --source-libraries "$project/.pipelang/references.json" --native-numeric-environment active-host
              --require-package-effects-coverage --profile "$profile" --output "$PWD/$artifact")
        "$compiler" "${args[@]}" --numeric-symbol telemetry_next --llc "$(command -v llc)" --print-package-target-lock > reference.lock
        jq -e '.numeric_symbol=="telemetry_next" and .object_mode=="numeric" and
            .numeric_environment=="active-host" and .full_effects_coverage and (.libraries|length)==2' reference.lock >/dev/null
        cp "$artifact" previous
        args+=(--package-target-lock "$PWD/reference.lock" --package-target-lock-sha256 "$(digest reference.lock)")
        "$compiler" "${args[@]}" --numeric-symbol telemetry_next --llc "$(command -v llc)"
        cmp previous "$artifact"
        for kind in close malloc renamed; do
            export CASE=$PWD/$kind KIND=$kind
            mkdir "$CASE"
            if [[ $kind == close ]]; then
                cat >"$CASE/addition.ll" <<'IR'

declare i32 @close(i32)
define void @dependency_fixture() nounwind {
    %unused = call i32 @close(i32 -1)
    ret void
}
IR
            elif [[ $kind == malloc ]]; then
                bits=$(jq -er .machine.pointer_bits ../target.json)
                cat >"$CASE/addition.ll" <<IR

declare ptr @malloc(i$bits)
define void @dependency_fixture() nounwind {
    %unused = call ptr @malloc(i$bits 8)
    ret void
}
IR
            fi
            status=0
            "$compiler" "${args[@]}" --numeric-symbol telemetry_next --llc "$proof/emission" \
                >"$kind/stdout" 2>"$kind/log" || status=$?
            test "$status" = 1
            test ! -s "$kind/stdout"
            if [[ $kind == renamed ]]; then
                llvm-nm --defined-only --extern-only "$kind/fixture.o" >"$kind/exports"
                grep -Eq ' _?other_numeric$' "$kind/exports"
                grep -Fxq 'pipelang-objectc: package object has no numeric entry: telemetry_next' "$kind/log"
            else
                llvm-nm --undefined-only --just-symbol-name "$kind/fixture.o" >"$kind/imports"
                grep -Exq "_?$kind" "$kind/imports"
                grep -Fxq "pipelang-objectc: numeric package object has undeclared external symbol: $kind" "$kind/log"
            fi
            cmp previous "$artifact"
            echo "$target $profile $kind refused"
        done
        cd ..
    done
done
verify
