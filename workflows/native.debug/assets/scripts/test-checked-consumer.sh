#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply the relocated SDK}
pin=${2:?Supply the manifest pin}
xtensa=${3:?Supply Espressif llc}
proof=${4:?Supply a fresh directory}
scope=${5:-registry}
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
cli="$sdk/bin/pipelang"
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
}
digest() {
    sha256sum < "$1" | cut -c1-64
}
verify
mkdir "$proof"
bash "$assets/scripts/stage-checked-consumer.sh" "$sdk" "$proof/input"
cd "$proof"
export BACKEND_MARKER="$proof/unexpected-backend"
cat > reject-llc <<'BACKEND'
#!/usr/bin/env bash
echo called > "$BACKEND_MARKER"
exit 91
BACKEND
chmod +x reject-llc
effects="$assets/telemetry-package/monitor.effects.json"
reviewed=(--package-effects "$effects" --package-effects-sha256 "$(digest "$effects")")
default_llc=$(command -v llc)
mismatch='package target lock does not match target, provider or resolved dependencies'
case "$scope" in
    registry)
        mapfile -t targets < "$assets/checked-targets.txt"
        test "${#targets[@]}" = 30
        ;;
    smoke) targets=(avr-atmega328p linux-x64) ;;
    *) exit 2 ;;
esac

# Use the installed CLI for package restore and the compiler independently
# to verify the same lock against the exact restored inputs.
compile() {
    local driver=$1 method=$2
    shift 2
    local arguments=(--project-root "$project" --project-entry CheckedConsumer.pipe
        --target "$target" --target-description "$PWD/target.json"
        --target-description-sha256 "$description" --profile "$profile"
        --llc "$backend" --entry "CheckedConsumer.Decoder.$method" --output "$PWD/$output")
    case "$driver" in
        cli)
            timeout 40 "$cli" build --offline --cache "$project/cache" --checked-scalar-v1 "${arguments[@]}" "$@"
            ;;
        direct)
            timeout 20 "$compiler" --source-libraries "$project/.pipelang/references.json" "${arguments[@]}" "$@"
            ;;
    esac
}
reject() {
    local label=$1 expected=$2 status=0
    shift 2
    backend="$proof/reject-llc" compile "$@" > "$label.stdout" 2> "$label.log" || status=$?
    if [[ $label == stage ]]; then
        test "$status" = 2
    else
        test "$status" = 1
    fi
    test ! -s "$label.stdout"
    test ! -e "$BACKEND_MARKER"
    grep -Fq -- "$expected" "$label.log"
    cmp prior "$output"
}
replay() {
    local lock=$1
    shift
    compile "$@" --package-target-lock "$PWD/$lock" --package-target-lock-sha256 "$(digest "$lock")"
    cmp prior "$output"
}

for target in "${targets[@]}"; do
    echo "$target"
    backend=$default_llc
    output=consumer.o
    case "$target" in
        windows-*) output=consumer.obj ;;
        xtensa-*) backend=$xtensa ;;
    esac
    for profile in debug release; do
        mkdir -p "$proof/$target/$profile"
        cd "$proof/$target/$profile"
        "$compiler" --target "$target" --describe-target --target-capabilities none > target.json
        description=$(digest target.json)
        project="$proof/input/project"
        compile direct Next "${reviewed[@]}" --print-package-target-lock > plain.lock
        cp "$output" prior
        plain=(--package-target-lock "$PWD/plain.lock" --package-target-lock-sha256 "$(digest plain.lock)")
        jq -e --arg target "$description" --arg effects "$(digest "$effects")" '
            .protocol == "pipelang.package-target-lock.v5" and
            .object_mode == "scalar" and .entry == "CheckedConsumer.Decoder.Next" and
            .target_description_sha256 == $target and .package_effects_sha256 == $effects and
            .full_effects_coverage == false and (.source_index_sha256 | test("^[0-9a-f]{64}$")) and
            (.libraries | length == 3)
        ' plain.lock >/dev/null
        replay plain.lock direct Next "${reviewed[@]}"
        reject scalar-entry "$mismatch" direct Adjust "${reviewed[@]}" "${plain[@]}"
        reject scalar-coverage "$mismatch" direct Next "${reviewed[@]}" "${plain[@]}" --require-package-effects-coverage
        jq -S '.object_mode = "runtime"' plain.lock > runtime.lock
        jq -S '(.libraries[] | select(.identity | startswith("NativeProof.TelemetryAlarm@"))).descriptor_sha256 = ("0" * 64)' \
            plain.lock > transitive.lock
        jq -S 'del(.object_mode, .entry, .source_index_sha256, .full_effects_coverage)
            | .protocol = "pipelang.package-target-lock.v2"' plain.lock > historical.lock
        for change in runtime transitive historical; do
            reject "scalar-$change" "$mismatch" direct Next "${reviewed[@]}" \
                --package-target-lock "$PWD/$change.lock" --package-target-lock-sha256 "$(digest "$change.lock")"
        done
        cp "$project/src/CheckedConsumer.pipe" original-scalar.pipe
        sed 's/sample + Monitor/sample - Monitor/' original-scalar.pipe > "$project/src/CheckedConsumer.pipe"
        reject scalar-source "$mismatch" direct Next "${reviewed[@]}" "${plain[@]}"
        cp original-scalar.pipe "$project/src/CheckedConsumer.pipe"
        reject wrong-abi "$mismatch" direct Next --checked-scalar-v1 "${reviewed[@]}" "${plain[@]}"
        compile direct Next --checked-scalar-v1 "${reviewed[@]}" --print-package-target-lock > next.lock
        cp "$output" prior
        next=(--package-target-lock "$PWD/next.lock" --package-target-lock-sha256 "$(digest next.lock)")
        reject legacy "$mismatch" direct Next "${reviewed[@]}" "${next[@]}"
        reject wrong-entry "$mismatch" direct Adjust --checked-scalar-v1 "${reviewed[@]}" "${next[@]}"
        reject wrong-coverage "$mismatch" direct Next --checked-scalar-v1 "${reviewed[@]}" "${next[@]}" --require-package-effects-coverage
        backend="$proof/reject-llc" compile direct Adjust --checked-scalar-v1 --print-package-effects > discovered.json
        test ! -e "$BACKEND_MARKER"
        cmp prior "$output"
        jq -e '[.operations[].method] == ["NativeProof.TelemetryAlarm.Alarm.Next",
               "NativeProof.TelemetryMonitor.Monitor.Observe"] and all(.operations[]; .requires == [])' discovered.json > /dev/null
        reject no-policy 'checked scalar packages require pinned effects or publisher declarations' direct Adjust --checked-scalar-v1
        for kind in missing excess; do
            message='has no capability declaration'
            if [[ $kind == excess ]]; then
                message='declares unobserved capability filesystem'
            fi
            changed="$proof/input/$kind.json"
            reject "$kind" "TelemetryAlarm.pipe:7: target $target package operation NativeProof.TelemetryAlarm.Alarm.Next $message" \
                direct Adjust --checked-scalar-v1 --package-effects "$changed" --package-effects-sha256 "$(digest "$changed")" \
                --print-package-target-lock
        done
        compile cli Adjust "${reviewed[@]}" --print-package-target-lock > sidecar.lock
        cp "$output" prior
        if [[ $target == linux-x64 ]]; then
            discovered=(--package-effects "$PWD/discovered.json" --package-effects-sha256 "$(digest discovered.json)")
            compile cli Adjust "${discovered[@]}" --print-package-target-lock > discovered.lock
            cmp prior "$output"
            replay discovered.lock direct Adjust --checked-scalar-v1 "${discovered[@]}"
        fi
        replay sidecar.lock direct Adjust --checked-scalar-v1 "${reviewed[@]}"
        project="$proof/input/publisher"
        compile cli Adjust --print-package-target-lock > publisher.lock
        cmp prior "$output"
        replay publisher.lock direct Adjust --checked-scalar-v1
        reject conflicting 'consumer package operations differ from pinned publisher requirements' \
            direct Adjust --checked-scalar-v1 --package-effects "$proof/input/missing.json" \
            --package-effects-sha256 "$(digest "$proof/input/missing.json")"
        reject incomplete 'unexercised package operation' direct Adjust --checked-scalar-v1 --require-package-effects-coverage
        if [[ $target == linux-x64 ]]; then
            pinned=(--package-target-lock "$PWD/publisher.lock" --package-target-lock-sha256 "$(digest publisher.lock)")
            replay publisher.lock cli Adjust
            # A matching machine and an admitted lock do not authorize a backend import.
            cat > import-llc <<'BACKEND'
#!/usr/bin/env bash
set -euo pipefail
cat >/dev/null
llc -filetype=obj -o - <<'IR'
target triple = "x86_64-unknown-linux-gnu"
declare i32 @open(ptr, i32)
define i32 @unexpected() {
    %result = call i32 @open(ptr null, i32 0)
    ret i32 %result
}
IR
BACKEND
            chmod +x import-llc
            # Replay the legacy entry with its own lock and the same controlled backend.
            status=0
            project="$proof/input/project" backend="$PWD/import-llc" compile direct Next "${reviewed[@]}" "${plain[@]}" \
                > legacy-import.stdout 2> legacy-import.log || status=$?
            test "$status" = 1
            test ! -s legacy-import.stdout
            grep -Fxq 'pipelang-objectc: checked scalar package: undeclared external symbol' legacy-import.log
            cmp prior "$output"
            for driver in direct cli; do
                options=()
                if [[ $driver == direct ]]; then
                    options+=(--checked-scalar-v1)
                fi
                status=0
                backend="$PWD/import-llc" compile "$driver" Adjust "${options[@]}" "${pinned[@]}" \
                    > "$driver-import.stdout" 2> "$driver-import.log" || status=$?
                test "$status" = 1
                test ! -s "$driver-import.stdout"
                grep -Fxq 'pipelang-objectc: checked scalar package: undeclared external symbol' "$driver-import.log"
                cmp prior "$output"
            done
            binding="$project/pipelang.host.json"
            mv "$binding" saved-host.json
            reject missing-host 'package restore needs a matching host binding' \
                direct Adjust --checked-scalar-v1 "${pinned[@]}"
            jq '.host_sdk_sha256 = ("0" * 64)' saved-host.json > "$binding"
            reject stale-host 'package host binding differs from installed SDK' \
                direct Adjust --checked-scalar-v1 "${pinned[@]}"
            reject stale-explicit-host 'package host binding differs from installed SDK' \
                direct Adjust --checked-scalar-v1 "${pinned[@]}" --sdk-prefix "$sdk" \
                --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin"
            cp saved-host.json "$binding"
            replay publisher.lock direct Adjust --checked-scalar-v1
            cp "$project/src/CheckedConsumer.pipe" original.pipe
            sed 's/sample + Monitor/sample - Monitor/' original.pipe > "$project/src/CheckedConsumer.pipe"
            reject changed-source "$mismatch" direct Adjust --checked-scalar-v1 "${pinned[@]}"
            cp original.pipe "$project/src/CheckedConsumer.pipe"
            jq -S '.entry_abi = "scalar"' publisher.lock > changed.lock
            reject changed-abi "$mismatch" direct Adjust --checked-scalar-v1 \
                --package-target-lock "$PWD/changed.lock" --package-target-lock-sha256 "$(digest changed.lock)"
        fi
        reject stage '--stage requires an executable build' cli Adjust --stage app.json
        for lock in sidecar.lock publisher.lock; do
            jq -e --arg pin "$description" '
                .protocol == "pipelang.package-target-lock.v3" and
                .entry == "CheckedConsumer.Decoder.Adjust" and .entry_abi == "checked-scalar-v1" and
                .target_description_sha256 == $pin and .full_effects_coverage == false and
                (.source_index_sha256 | test("^[0-9a-f]{64}$")) and (.libraries | length == 3)
            ' "$lock" > /dev/null
        done
        sha256sum "$output" target.json *.lock > receipt.sha256
    done
    for lock in plain.lock next.lock sidecar.lock publisher.lock; do
        cmp "../debug/$lock" "$lock"
    done
done
for graph in project publisher; do
    (cd "$proof/input/$graph" && sha256sum --check --status inputs.sha256)
    printf 'downloads=0\nbytes=0\n' | cmp - "$proof/input/$graph/.pipelang/install.receipt"
done
verify
