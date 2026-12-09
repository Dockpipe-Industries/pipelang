#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_TCP_PROOF:?Select a new absolute proof directory}"
: "${PIPELANG_TCP_SDK:?Select the installed PipeLang SDK prefix}"
: "${PIPELANG_TCP_SDK_SHA256:?Pin the installed SDK manifest}"
: "${PIPELANG_TCP_RUNNER:?Select the independently qualified native runner}"
: "${PIPELANG_TCP_RUNNER_SHA256:?Pin the qualified runner}"
: "${PIPELANG_TCP_LLC:?Select the absolute LLVM llc executable}"
: "${PIPELANG_TCP_CXX:?Select the absolute compiler used to build the SDK}"

proof=$PIPELANG_TCP_PROOF
sdk=$PIPELANG_TCP_SDK
runner=$PIPELANG_TCP_RUNNER
llc=$PIPELANG_TCP_LLC
compiler=$PIPELANG_TCP_CXX
manifest="share/pipelang-model/sdk-manifest.json"
assets="$PWD/workflows/test/assets/tcp"
debug_scripts="$PWD/workflows/native.debug/assets/scripts"
runtime_source="$PWD/sdk/pipeview/model/native"
runtime="$sdk/share/pipelang-model/native-application"
tool="$sdk/bin/pipelang-sdk-tool"

if [[ "$(uname -s)/$(uname -m)" != Linux/x86_64 ]]; then
    echo 'The installed TCP qualification requires Linux x64' >&2
    exit 1
fi

if [[ "${1:-}" != --inside ]]; then
    for path in "$proof" "$sdk" "$runner" "$llc" "$compiler"; do
        if [[ "$path" != /* || "$path" != "$(realpath -m "$path")" ]]; then
            printf 'TCP proof requires a canonical absolute path [%s]\n' "$path" >&2
            exit 1
        fi
    done
    if [[ "$proof/" == "$PWD/"* ]]; then
        echo 'TCP proof must be outside the source checkout' >&2
        exit 1
    fi

    printf '%s  %s\n' "$PIPELANG_TCP_RUNNER_SHA256" "$runner" | sha256sum --check --status
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 240 -- \
        /usr/bin/env PIPELANG_TCP_PROOF="$proof" PIPELANG_TCP_SDK="$sdk" \
        PIPELANG_TCP_SDK_SHA256="$PIPELANG_TCP_SDK_SHA256" PIPELANG_TCP_RUNNER="$runner" \
        PIPELANG_TCP_RUNNER_SHA256="$PIPELANG_TCP_RUNNER_SHA256" \
        PIPELANG_TCP_LLC="$llc" PIPELANG_TCP_CXX="$compiler" /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?TCP tests require aggregate containment}"

unit() {
    local name=$1 limit=$2
    shift 2
    local prefix="$proof/$name"
    if ! "$runner" unit --output "$prefix" --estate "$proof" --timeout "$limit" -- \
        "$@" > "$prefix.launcher.log" 2>&1; then
        cat "$prefix.launcher.log" >&2
        if [[ -f "$prefix.output" ]]; then
            tail -c 8000 "$prefix.output" >&2
        fi
        exit 1
    fi
    printf '%s passed\n' "$name"
}

trace="$PWD/workflows/build/assets/scripts/trace-executions.sh"
traced_unit() {
    local name=$1 limit=$2
    shift 2
    unit "$name" "$limit" /bin/sh "$trace" "$proof/$name.exec" "$@"
    unit "$name-audit" 10 "$tool" audit-exec --trace "$proof/$name.exec" --output "$proof/$name.audit.json"
}

unit verify 15 "$tool" verify --prefix "$sdk" --manifest "$sdk/$manifest" --sha256 "$PIPELANG_TCP_SDK_SHA256"
unit relocate 15 /usr/bin/cp -a "$sdk" "$proof/relocated-sdk"
relocated="$proof/relocated-sdk"
unit relocated-verify 15 "$tool" verify --prefix "$relocated" --manifest "$relocated/$manifest" \
    --sha256 "$PIPELANG_TCP_SDK_SHA256"
printf '%s\n' "$compiler" > "$proof/compiler.path"
traced_unit link-sdk 30 /bin/bash "$debug_scripts/stage-runtime-sdk.sh" "$runtime/pipelang-objectc" \
    "$runtime/libpipelang_native_app_runtime.a" "$proof/link-sdk" "$proof/compiler.path" "$tool"

mkdir -p "$proof/consumer/src"
cp "$assets/Entry.pipe" "$proof/consumer/src/Entry.pipe"
jq -n --arg pin "$PIPELANG_TCP_SDK_SHA256" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Networking", sdk_manifest_sha256: $pin}]
}' > "$proof/references.json"

for profile in debug release; do
    traced_unit "compile-$profile" 30 "$relocated/share/pipelang-model/native-application/pipelang-objectc" \
        --executable --target linux-x64 --profile "$profile" --entry NativeProof.Tcp.Entry.Run \
        --project-root "$proof/consumer" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
        --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest" --sdk-manifest-sha256 "$PIPELANG_TCP_SDK_SHA256" \
        --llc "$llc" --linker /usr/bin/ld --link-sdk "$proof/link-sdk" \
        --link-sdk-sha256 "$(<"$proof/link-sdk/link-sdk.sha256")" --output "$proof/peers-$profile"
    traced_unit "peers-$profile" 10 "$proof/peers-$profile"
done

mkdir -p "$proof/byte-lifetime/src"
cp "$assets/ByteLifetime.pipe" "$proof/byte-lifetime/src/ByteLifetime.pipe"
traced_unit compile-byte-lifetime 30 "$relocated/share/pipelang-model/native-application/pipelang-objectc" \
    --executable --target linux-x64 --profile release --entry NativeProof.ByteLifetime.Entry.Run \
    --project-root "$proof/byte-lifetime" --project-entry ByteLifetime.pipe --source-libraries "$proof/references.json" \
    --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest" --sdk-manifest-sha256 "$PIPELANG_TCP_SDK_SHA256" \
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$proof/link-sdk" \
    --link-sdk-sha256 "$(<"$proof/link-sdk/link-sdk.sha256")" --output "$proof/byte-lifetime/host"
traced_unit byte-lifetime 10 "$proof/byte-lifetime/host" 0

prove_synchronous_byte_lifetime() {
    local name=$1 fixture=$2 size=$3
    local project="$proof/$name"
    local profile
    mkdir -p "$project/src"
    cp "$assets/$fixture.pipe" "$project/src/"
    unit "$name-input" 5 /usr/bin/truncate -s "$size" "$project/input"
    for profile in debug release; do
        traced_unit "compile-$name-$profile" 30 \
            "$relocated/share/pipelang-model/native-application/pipelang-objectc" \
            --executable --target linux-x64 --profile "$profile" --entry "NativeProof.$fixture.Entry.Run" \
            --project-root "$project" --project-entry "$fixture.pipe" \
            --source-libraries "$proof/references.json" \
            --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest" --sdk-manifest-sha256 "$PIPELANG_TCP_SDK_SHA256" \
            --llc "$llc" --linker /usr/bin/ld --link-sdk "$proof/link-sdk" \
            --link-sdk-sha256 "$(<"$proof/link-sdk/link-sdk.sha256")" --output "$project/$profile"
        traced_unit "$name-$profile" 10 "$project/$profile" "$project/input"
    done
}
prove_synchronous_byte_lifetime synchronous-byte-lifetime SynchronousByteLifetime 65536
prove_synchronous_byte_lifetime synchronous-byte-root-release SynchronousByteRootRelease 1048576

mkdir -p "$proof/stack/src"
cp "$assets/StackBudget.pipe" "$proof/stack/src/StackBudget.pipe"
stack_compiler=("$relocated/share/pipelang-model/native-application/pipelang-objectc"
    --runtime --target linux-x64 --profile release --llc "$llc"
    --project-root "$proof/stack" --project-entry StackBudget.pipe --source-libraries "$proof/references.json"
    --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest" --sdk-manifest-sha256 "$PIPELANG_TCP_SDK_SHA256")
traced_unit stack-accept 30 "${stack_compiler[@]}" \
    --entry NativeProof.TcpStackBudget.App.Admit --output "$proof/stack-accepted.o"
traced_unit stack-reject 30 /bin/bash -c '
    diagnostic=$1
    object=$2
    shift 2
    status=0
    "$@" --output "$object" > "$diagnostic" 2>&1 || status=$?
    test "$status" -eq 1 && test ! -e "$object" &&
        grep -F "native recursive call chain exceeds the stack storage limit" "$diagnostic"
' tcp-stack-reject "$proof/stack-rejected.log" "$proof/stack-rejected.o" "${stack_compiler[@]}" \
    --entry NativeProof.TcpStackBudget.App.Reject

flags=(-std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -Wl,--wrap=close,--wrap=socket,--wrap=accept4 -Wl,--wrap=poll -Wl,--wrap=__poll_chk
       -I "$sdk/include" -I "$runtime_source/src")
sources=("$runtime_source/src/NativeTcp.cpp" "$runtime_source/src/NativeTcpDependency.cpp" "$runtime_source/src/NativeBytes.cpp" "$assets/DescriptorContracts.cpp")
traced_unit descriptor-build 45 "$compiler" "${flags[@]}" -O2 "${sources[@]}" -o "$proof/descriptors"
traced_unit descriptors 5 "$proof/descriptors"
traced_unit descriptor-sanitizer-build 60 "$compiler" "${flags[@]}" -O1 -g1 -fno-omit-frame-pointer \
    -fno-pie -no-pie -fsanitize=address,undefined "${sources[@]}" -o "$proof/descriptors-sanitized"
unit descriptors-sanitized 8 /usr/bin/env ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
    UBSAN_OPTIONS=halt_on_error=1 "$proof/descriptors-sanitized"
