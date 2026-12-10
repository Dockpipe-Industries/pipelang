#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
compiler_record=$2
llc=$3
include=$4
runtime_headers=$5
proof=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
cxx=$(<"$compiler_record")
source="$assets/CompactIntegerInitializers.pipe"
digest=$(<"$sdk/link-sdk.sha256")
entry=NativeProof.CompactIntegerInitializers.App.Run
mkdir "$proof"

# Capture the actual IR and object that the native executable build consumes.
cat > "$proof/capture-llc" <<'SH'
#!/bin/bash
set -euo pipefail
tee "$PIPELANG_PROOF_LLVM_IR" | "$PIPELANG_PROOF_REAL_LLC" "$@" | tee "$PIPELANG_PROOF_OBJECT"
SH
chmod 0700 "$proof/capture-llc"
export PIPELANG_PROOF_REAL_LLC="$llc"

"$cxx" -std=c++20 -O2 -pthread -Wall -Wextra -Wpedantic -Werror \
    -I "$include" -I "$runtime_headers" -c "$assets/CompactIntegerInitializersBudget.cpp" \
    -o "$proof/driver.o"
common=(--executable --source "$source" --entry "$entry" --llc "$proof/capture-llc"
    --linker /usr/bin/ld --link-sdk "$sdk" --link-sdk-sha256 "$digest")

expect_failure() {
    local app=$1
    local input=$2
    local message=$3
    shift 3
    local status=0
    env -i "$app" "$input" "$@" > "$app.stdout" 2> "$app.stderr" || status=$?
    test "$status" -eq 1
    test ! -s "$app.stdout"
    grep -Fx "$message" "$app.stderr"
}

for variant in packed debug traced; do
    options=(--profile release)
    if [[ $variant == debug ]]; then
        options=(--profile debug)
    elif [[ $variant == traced ]]; then
        options+=(--source-trace)
    fi

    app="$proof/$variant"
    export PIPELANG_PROOF_LLVM_IR="$app.ll"
    export PIPELANG_PROOF_OBJECT="$app.o"
    "$sdk/pipelang-objectc" "${common[@]}" "${options[@]}" --output "$app"
    if [[ $variant == packed ]]; then
        grep -F 'private unnamed_addr constant [17 x %pipe.integer.initializer]' "$app.ll"
        grep -F 'call i32 @.pipe.run.integer.initializers' "$app.ll"
    elif grep -qF '@.pipe.run.integer.initializers' "$app.ll"; then
        printf 'Compact integer initializers changed the %s path.\n' "$variant" >&2
        exit 1
    fi

    test "$(env -i "$app" 137)" = 10
    test "$(env -i "$app" -137)" = -10
    test "$(env -i "$app" 42)" = 43
    test "$(env -i "$app" 9223372036854775807)" = 41
    status=0
    env -i "$app" 137 --cancel > "$app.cancel.stdout" 2> "$app.cancel.stderr" || status=$?
    test "$status" -eq 2
    test ! -s "$app.cancel.stdout"
    grep -Fx 'native invocation cancelled' "$app.cancel.stderr"
    expect_failure "$app" 3074457345618258603 'integer multiplication overflow'
    if [[ $variant == traced ]]; then
        expect_failure "$app" 9223372036854775806 'integer addition overflow' --source-trace
        grep -Fx '  at NativeProof.CompactIntegerInitializers.App.Run (CompactIntegerInitializers.pipe:35)' "$app.stderr"
        grep -F '!DILocation(line: 9,' "$app.ll"
        grep -F '!DILocation(line: 25,' "$app.ll"
    else
        expect_failure "$app" 9223372036854775806 'integer addition overflow'
    fi

    "$cxx" -no-pie -pthread "$proof/driver.o" "$app.o" "$sdk/libpipelang_native_app_runtime.a" \
        -o "$app-budget"
    env -i "$app-budget" > "$app.budget"
done

cmp "$proof/debug.budget" "$proof/packed.budget"
cmp "$proof/traced.budget" "$proof/packed.budget"
cat "$proof/packed.budget"
