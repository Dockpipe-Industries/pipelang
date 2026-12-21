#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

# Run on the target, or use --build-only and deliver the resulting executables
# to an isolated worker. Each test needs a fresh working directory.
compiler=${PIPELANG_PLATFORM_CXX:?Select the absolute target C++ compiler}
proof=${PIPELANG_PLATFORM_PROOF:?Select a new absolute proof directory}
[[ "$compiler" == /* && -x "$compiler" && "$proof" == /* ]]
assets=$(cd "$(dirname "$0")/.." && pwd -P)
root=$(cd "$assets/../../.." && pwd -P)
native="$root/sdk/pipeview/model/native"
mode=${1:-${PIPELANG_PLATFORM_MODE:-}}
case "$mode" in
    ""|--build-only) ;;
    *) exit 2 ;;
esac

common=(-std=c++20 -Wall -Wextra -Wpedantic -Werror "-I$native/include" "-I$native/src")
tcp_link=-pthread
file_link=-pthread
process=NativeProcess
fixture=PosixProcessRuntime
suffix=
case "$("$compiler" -dumpmachine)" in
    *mingw*|*windows-gnu*)
        common+=(-static)
        tcp_link=-lws2_32
        file_link=-lntdll
        process=NativeProcessWindows
        fixture=WindowsProcessRuntime
        suffix=.exe
        ;;
    *apple-darwin*|x86_64-*linux*) common+=(-pthread) ;;
    *) echo "Unsupported native process target" >&2; exit 2 ;;
esac

mkdir "$proof"
"$compiler" "${common[@]}" "$assets/../../test/assets/tcp/PortableContracts.cpp" \
    "$native/src/NativeTcp.cpp" "$tcp_link" -o "$proof/tcp$suffix"
"$compiler" "${common[@]}" "$assets/PortableFileRuntime.cpp" \
    "$native/src/NativeFileInput.cpp" "$native/src/NativeFileOutput.cpp" -o "$proof/files$suffix"
"$compiler" "${common[@]}" "$assets/TransferFileRuntime.cpp" "$native/src/NativeFileOutput.cpp" \
    "$native/src/NativeDependencyResources.cpp" "$root/modules/file-streams/native-binding/FileRange.cpp" \
    "$file_link" -o "$proof/range$suffix"
"$compiler" "${common[@]}" "$assets/$fixture.cpp" "$native/src/$process.cpp" -o "$proof/process$suffix"

"$compiler" "${common[@]}" "$assets/PlatformRuntime.cpp" "$root/modules/platform/native-binding/Platform.cpp" \
    "$native/src/NativeDependencyResources.cpp" "$native/src/$process.cpp" "$tcp_link" "$file_link" -o "$proof/platform$suffix"

if [[ "$mode" != --build-only ]]; then
    cd "$proof"
    export INHERIT_TEST=parent
    for contract in tcp files range process platform; do
        "./$contract$suffix"
    done
fi
