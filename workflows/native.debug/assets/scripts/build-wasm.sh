#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
compiler=$1
llc=$2
linker=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
select_source="$assets/../../../examples/native/Select.pipe"
scanner="$assets/../../check/assets/scripts/qualification-wasm.awk"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$linker" "$scanner" "$select_source" "$assets/Legacy.pipe" \
    "$assets/TelemetryAlarm.pipe" "$assets/wasm-browser.ll" "$assets/wasm-wasi.ll" > inputs.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$@" > "$name.log" 2>&1; then
        echo "Unexpected success for $target $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
}
cat > substitute <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
cat >/dev/null
cat "$SUBSTITUTE"
EOF
chmod +x substitute

check_module() {
    local module=$1
    od -An -v -tu1 "$module" | awk -v target="$target" -v expected_objects=3 -v total="$(wc -c < "$module")" \
        -f "$scanner" > "$module.actual" || return 1
    if ! cmp -s expected.tsv "$module.actual"; then
        echo 'unexpected import signature or memory policy' >&2
        return 1
    fi
}


for environment in browser wasi restricted; do
    target=wasm32-$environment
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --target "$target" --describe-target > target.json
    triple=wasm32-unknown-unknown
    expected=$environment
    if [[ "$environment" == wasi ]]; then
        triple=wasm32-unknown-wasi
        expected=wasi-preview1
    fi
    jq -e --arg target "$target" --arg triple "$triple" --arg environment "$expected" '
        .id == $target and .machine.triple == $triple and .machine.architecture == "wasm32" and
        .machine.pointer_bits == 32 and .machine.pipelang_int_bits == 64 and
        .machine.object_format == "wasm" and .environment.name == $environment and
        .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == []
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
    harness=()
    {
        case "$environment" in
            browser)
                printf 'import\tui\tredraw\tfunction\ti32\t\n'
                ;;
            wasi)
                printf 'import\twasi_snapshot_preview1\tpath_open\tfunction\ti32,i32,i32,i32,i32,i64,i64,i32,i32\ti32\n'
                printf 'import\twasi_snapshot_preview1\tfd_close\tfunction\ti32\ti32\n'
                printf 'import\twasi_snapshot_preview1\tproc_exit\tfunction\ti32\t\n'
                ;;
        esac
        printf 'memory\t2\t3\tfalse\n'
    } > expected.tsv
    if [[ "$environment" != restricted ]]; then
        "$llc" -mtriple="$triple" -filetype=obj "$assets/wasm-$environment.ll" -o harness.o
        harness=(harness.o --export=probe)
        if [[ "$environment" == wasi ]]; then
            harness=(harness.o --export=_start)
        fi
    fi
    for profile in debug release; do
        objects=()
        for name in Select Legacy TelemetryAlarm; do
            source="$assets/$name.pipe"
            case "$name" in
                Select)
                    source=$select_source
                    entry=Select.Selection.Select
                    ;;
                Legacy) entry=Legacy.Legacy.Echo ;;
                TelemetryAlarm) entry=NativeProof.TelemetryAlarm.Alarm.Next ;;
            esac
            object="$profile.$name.o"
            "$compiler" "${arguments[@]}" --source "$source" --entry "$entry" --llc "$llc" \
                --profile "$profile" --output "$PWD/$object"
            "$llvm/llvm-readobj" --sections --symbols "$object" > "$object.headers"
            sha256sum "$object" >> modules.sha256
            objects+=("$object")
        done
        "$linker" --no-entry --export-memory --initial-memory=131072 --max-memory=196608 \
            --export=Select.Selection.Select --export=Legacy.Legacy.Echo --export=NativeProof.TelemetryAlarm.Alarm.Next \
            "${objects[@]}" "${harness[@]}" -o "$profile.wasm"
        check_module "$profile.wasm"
        sha256sum "$profile.wasm" >> modules.sha256
    done
    "$linker" --no-entry --export-memory --initial-memory=131072 --max-memory=262144 \
        --export=Select.Selection.Select "${objects[@]}" "${harness[@]}" -o too-large.wasm
    reject memory 'unexpected import signature or memory policy' check_module too-large.wasm
    sed 's/wasm32-/wasm64-/g' release.wasm > wrong-width.wasm
    reject width 'mixed target markers' check_module wrong-width.wasm
    if [[ "$environment" == browser ]]; then
        sed -e 's/@redraw(i32)/@redraw(i64)/' -e 's/@redraw(i32 %pixel)/@redraw(i64 %value)/' \
            "$assets/wasm-browser.ll" > wrong-signature.ll
        "$llc" -mtriple="$triple" -filetype=obj wrong-signature.ll -o wrong-signature.o
        "$linker" --no-entry --export-memory --initial-memory=131072 --max-memory=196608 \
            --export=probe "${objects[@]}" wrong-signature.o -o wrong-signature.wasm
        reject signature 'unexpected import signature or memory policy' check_module wrong-signature.wasm
    fi
    reject network 'has no runtime for network' "$compiler" --target "$target" --describe-target --target-capabilities network
    reject runtime 'runtime is unavailable' "$compiler" "${arguments[@]}" --runtime --llc "$llc" \
        --source "$select_source" --entry Select.Selection.Select --output "$PWD/release.Select.o"
done

for target in wasm32-browser wasm32-wasi wasm32-restricted; do
    cd "$proof/$target"
    arguments=(--target "$target" --llc "$proof/substitute" --source "$select_source"
        --entry Select.Selection.Select --output "$PWD/release.Select.o")
    harness=()
    case "$target" in
        wasm32-browser) harness=(harness.o --export=probe) ;;
        wasm32-wasi) harness=(harness.o --export=_start) ;;
    esac
    for other in wasm32-browser wasm32-wasi wasm32-restricted; do
        if [[ "$other" == "$target" ]]; then
            continue
        fi
        export SUBSTITUTE="$proof/$other/release.Select.o"
        reject "$other" 'Expected a tagged wasm32 scalar object' "$compiler" "${arguments[@]}"
        description="$proof/$other/target.json"
        digest=$(sha256sum < "$description" | cut -d' ' -f1)
        reject "$other-description" 'target description does not match' "$compiler" "${arguments[@]}" \
            --target-description "$description" --target-description-sha256 "$digest"
        # A valid module can combine perfectly compatible Wasm signatures
        # from incompatible environments. The tag check must still fail.
        "$linker" --no-entry --export-memory --initial-memory=131072 --max-memory=196608 \
            --export=Select.Selection.Select --export=Legacy.Legacy.Echo --export=NativeProof.TelemetryAlarm.Alarm.Next \
            release.Select.o "$proof/$other/release.Legacy.o" release.TelemetryAlarm.o "${harness[@]}" -o "$other-mixed.wasm"
        reject "$other-mixed" 'wrong target marker length' check_module "$other-mixed.wasm"
    done
    # Preserve the tag while changing a linker input into an unknown import.
    LC_ALL=C sed 's/__linear_memory/__foreign_input/g' release.Select.o > foreign.o
    head -c 32 release.Select.o > truncated.o
    cp release.Select.o overflow.o
    printf '\200\200\200\200\020' | dd of=overflow.o bs=1 seek=9 conv=notrunc status=none
    for bad in foreign.o truncated.o overflow.o release.wasm; do
        export SUBSTITUTE="$PWD/$bad"
        reject "$bad" 'Expected a tagged wasm32 scalar object' "$compiler" "${arguments[@]}"
    done
    sha256sum --check --status modules.sha256
done
sha256sum --check --status "$proof/inputs.sha256"
