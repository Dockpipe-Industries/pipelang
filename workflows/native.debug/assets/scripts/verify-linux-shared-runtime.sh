#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

export LC_ALL=C

sdk=$1
link_sdk=$2
llc=$3
linker=$4
proof=$5
assets=$(cd "$(dirname "$0")/.." && pwd -P)
runtime=libpipelang_native_app_runtime.so.19
source="$assets/ProcessArguments.pipe"
entry=NativeProof.ProcessArguments.App.Run
compiler="$sdk/bin/pipelang"
digest=$(<"$link_sdk/link-sdk.sha256")

mkdir -p "$proof/bundle" "$proof/relocated"
common_options=(--source "$source" --entry "$entry" --llc "$llc"
    --linker "$linker" --link-sdk "$link_sdk" --link-sdk-sha256 "$digest")
options=(build --linux-shared-runtime "${common_options[@]}")
for profile in debug release; do
    "$compiler" "${options[@]}" --profile "$profile" --output "$proof/bundle/app-$profile"
    test "$(env -i "$proof/bundle/app-$profile")" = 17
    test "$(env -i "$proof/bundle/app-$profile" '' 'two words' --source-trace '你好')" = 42
    test "$(env -i "$proof/bundle/app-$profile" --cancel)" = -1

    status=0
    env -i "$proof/bundle/app-$profile" "$(printf '\377')" > "$proof/$profile.stdout" \
        2> "$proof/$profile.stderr" || status=$?
    test "$status" -eq 1
    test ! -s "$proof/$profile.stdout"
    grep -Fi 'UTF-8' "$proof/$profile.stderr"
done

cmp "$link_sdk/$runtime" "$proof/bundle/$runtime"
cp "$proof/bundle/app-release" "$proof/last-good"
cp "$proof/bundle/app-debug" "$proof/bundle/app-release" "$proof/bundle/$runtime" "$proof/relocated/"
bash "$assets/scripts/verify-linux-runtime-load.sh" "$proof/relocated" "$link_sdk" "$proof"
test "$(env -i "$proof/relocated/app-release" '' 'two words' --source-trace '你好')" = 42
readelf -Wd "$proof/relocated/app-release" > "$proof/app.dynamic"
grep -F "Shared library: [$runtime]" "$proof/app.dynamic"
grep -F 'Library runpath: [$ORIGIN]' "$proof/app.dynamic"
readelf -Wl "$proof/relocated/app-release" > "$proof/app.headers"
grep -F 'ld-linux-' "$proof/app.headers"

# Concurrent apps may publish the same immutable runtime in a fresh directory.
mkdir "$proof/concurrent"
"$compiler" "${options[@]}" --profile release --output "$proof/concurrent/first" > "$proof/first.log" 2>&1 &
first=$!
"$compiler" "${options[@]}" --profile release --output "$proof/concurrent/second" > "$proof/second.log" 2>&1 &
second=$!
wait "$first"
wait "$second"
cmp "$proof/concurrent/first" "$proof/concurrent/second"
cmp "$proof/last-good" "$proof/concurrent/first"
cmp "$proof/bundle/$runtime" "$proof/concurrent/$runtime"

# Neither Linux link mode may use the runtime's reserved name for an executable.
for mode in static shared; do
    runtime_options=()
    if [[ "$mode" == shared ]]; then
        runtime_options+=(--linux-shared-runtime)
    fi
    if "$compiler" build "${runtime_options[@]}" "${common_options[@]}" \
        --output "$proof/bundle/$runtime" > "$proof/reserved-$mode.log" 2>&1; then
        exit 1
    fi
    grep -F 'Linux executable output cannot have the installed shared runtime name' "$proof/reserved-$mode.log"
    cmp "$link_sdk/$runtime" "$proof/bundle/$runtime"
done
test "$(env -i "$proof/bundle/app-release")" = 17

# Existing application files and a differently pinned runtime are independent
# of the output from a rejected build.
mkdir "$proof/conflict"
cp "$proof/last-good" "$proof/conflict/app"
printf '%s\n' 'unrelated runtime' > "$proof/conflict/$runtime"
if "$compiler" "${options[@]}" --output "$proof/conflict/app" > "$proof/conflict.log" 2>&1; then
    exit 1
fi
grep -F 'Linux shared runtime at the destination differs' "$proof/conflict.log"
cmp "$proof/last-good" "$proof/conflict/app"
test "$(cat "$proof/conflict/$runtime")" = 'unrelated runtime'

# A linker output that omits the relative runtime lookup cannot be published.
cat > "$proof/missing-runpath-linker" <<'SH'
#!/bin/bash
set -euo pipefail
arguments=()
while (($#)); do
    if [[ "$1" == -rpath ]]; then
        shift 2
    else
        arguments+=("$1")
        shift
    fi
done
exec "$PIPELANG_PROOF_LINKER" "${arguments[@]}"
SH
chmod 0700 "$proof/missing-runpath-linker"
export PIPELANG_PROOF_LINKER="$linker"
if "$compiler" build --linux-shared-runtime --source "$source" --entry "$entry" --llc "$llc" \
    --linker "$proof/missing-runpath-linker" --link-sdk "$link_sdk" --link-sdk-sha256 "$digest" \
    --output "$proof/bundle/app-release" > "$proof/missing-runpath.log" 2>&1; then
    exit 1
fi
grep -F 'Linux executable does not reference its pinned runtime beside the app' "$proof/missing-runpath.log"
cmp "$proof/last-good" "$proof/bundle/app-release"

# Drift after linking is caught before either member of the package is replaced.
cp -R "$link_sdk" "$proof/drifting-sdk"
cat > "$proof/drifting-linker" <<'SH'
#!/bin/sh
set -eu
"$PIPELANG_PROOF_LINKER" "$@"
printf '%s\n' 'drift' >> "$PIPELANG_PROOF_MUTATED_LIBC"
SH
chmod 0700 "$proof/drifting-linker"
export PIPELANG_PROOF_LINKER="$linker"
export PIPELANG_PROOF_MUTATED_LIBC="$proof/drifting-sdk/libc.so.6"
if "$compiler" build --linux-shared-runtime --source "$source" --entry "$entry" --llc "$llc" \
    --linker "$proof/drifting-linker" --link-sdk "$proof/drifting-sdk" --link-sdk-sha256 "$digest" \
    --output "$proof/bundle/app-release" > "$proof/drift.log" 2>&1; then
    exit 1
fi
grep -F 'installed SDK content differs from its pinned manifest' "$proof/drift.log"
cmp "$proof/last-good" "$proof/bundle/app-release"
cmp "$proof/relocated/$runtime" "$proof/bundle/$runtime"

cat > "$proof/staging-drift-linker" <<'SH_INNER'
#!/bin/sh
set -eu
"$PIPELANG_PROOF_LINKER" "$@"
printf '%s\n' 'drift' >> libpipelang_native_app_runtime.so.19
SH_INNER
chmod 0700 "$proof/staging-drift-linker"
if "$compiler" build --linux-shared-runtime --source "$source" --entry "$entry" --llc "$llc" \
    --linker "$proof/staging-drift-linker" --link-sdk "$link_sdk" --link-sdk-sha256 "$digest" \
    --output "$proof/bundle/app-release" > "$proof/staging-drift.log" 2>&1; then
    exit 1
fi
grep -F 'Linux shared runtime staging changed during linking' "$proof/staging-drift.log"
cmp "$proof/last-good" "$proof/bundle/app-release"
cmp "$proof/relocated/$runtime" "$proof/bundle/$runtime"
