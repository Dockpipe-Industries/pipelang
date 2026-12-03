#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
sdk=$2
llc=$3
proof=$4
installed_sdk=$5
installed_manifest=$6
installed_digest=$7
assets=$(cd "$(dirname "$0")/.." && pwd -P)
cxx=$(<"$build/native-app-runtime-compiler")
sdk_tool="$installed_sdk/bin/pipelang-sdk-tool"
link_digest=$(<"$sdk/link-sdk.sha256")
object_compiler="$sdk/pipelang-objectc"
process_library="$(dirname "$installed_manifest")/libraries/processes"

"$sdk_tool" verify --prefix "$installed_sdk" --manifest "$installed_manifest" --sha256 "$installed_digest"
"$sdk_tool" verify --prefix "$sdk" --manifest "$sdk/link-sdk.json" --sha256 "$link_digest"
mkdir -p "$proof/project/src" "$proof/tool work" "$proof/ownership" "$proof/sanitizer"
cp "$assets/ExternalTools.pipe" "$proof/project/src/Entry.pipe"
cp "$PWD/examples/native/Select.pipe" "$proof/Select.pipe"
digest=$(sha256sum "$process_library/library.json" | cut -d ' ' -f 1)
jq -n --arg root "$process_library" --arg digest "$digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{root: $root, descriptor: "library.json", sha256: $digest}]
}' > "$proof/references.json"

/usr/bin/as --64 "$assets/entry.s" -o "$proof/tool work/entry.o"
runtime="$PWD/sdk/pipeview/model/native"
fixture_sources=("$runtime/src/NativeProcess.cpp" "$assets/ExternalProcessFixture.cpp")
fixture_flags=("-Wl,--wrap=kill" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$runtime/include" -I "$runtime/src")
"$cxx" "${fixture_flags[@]}" -O2 "${fixture_sources[@]}" -o "$proof/child"
(cd "$proof/ownership" && "$proof/child")
"$cxx" "${fixture_flags[@]}" -O1 -g1 -fno-omit-frame-pointer -fno-pie -no-pie \
    -fsanitize=address,undefined "${fixture_sources[@]}" -o "$proof/child-sanitized"
(cd "$proof/sanitizer" && ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$proof/child-sanitized")
printf '%s\n' 'Normal and sanitized process ownership checks passed.'

for profile in debug release; do
    app="$proof/runner-$profile"
    "$object_compiler" --executable --target linux-x64 --profile "$profile" --entry NativeProof.ExternalTools.Runner.Run \
        --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
        --llc "$llc" --linker /usr/bin/ld --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$app"
    env -i PATH=/no-tools PIPELANG_EXPECTED_CWD="$proof/tool work" "$app" "$proof/tool work" "$sdk_tool" \
        "$installed_sdk" "$installed_manifest" "$installed_digest" "$object_compiler" "$llc" \
        "$proof/Select.pipe" "$assets/UnboundToolCall.pipe" "$proof/child"
    test -x "$proof/tool work/selected tool"
    test ! -e "$proof/tool work/refused.o"
    rm "$proof/tool work/selected tool" "$proof/tool work/select.o"
    printf '%s\n' "$profile standalone runner passed SDK verification, compile, link, execution and compiler rejection."

    cancellation_object="$proof/cancellation-$profile.o"
    "$object_compiler" --target linux-x64 --profile "$profile" --entry NativeProof.ExternalTools.CancellationProbe.Run \
        --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
        --host-symbol proof_process_cancellation --llc "$llc" --output "$cancellation_object"
    "$cxx" -std=c++20 -O2 -pthread -Wall -Wextra -Wpedantic -Werror -I "$runtime/include" \
        "$assets/ExternalProcessCancellation.cpp" "$cancellation_object" "$sdk/libpipelang_native_app_runtime.a" \
        -o "$proof/cancellation-$profile"
    mkdir "$proof/cancellation-$profile.work"
    "$proof/cancellation-$profile" "$proof/child" "$proof/cancellation-$profile.work"
    printf '%s\n' "$profile hosted PipeLang probe passed live caller cancellation."

done

{
    git rev-parse HEAD
    printf 'installed manifest %s\nlink manifest %s\n' "$installed_digest" "$link_digest"
    sha256sum "$object_compiler" "$sdk_tool" "$llc" /usr/bin/ld
} > "$proof/inputs.txt"
