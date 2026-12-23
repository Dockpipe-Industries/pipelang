#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Inspect each selected PE image's COFF machine, even when Windows could run
# it under emulation. Do not accept a matching output triple by itself.
native_windows_image() {
    local filename=$1 host=$2 start machine
    start=$(od -An -tu4 -j 60 -N 4 "$filename" | tr -d '[:space:]') || return 1
    if [[ ! "$start" =~ ^[0-9]+$ || "$start" -gt 1048576 ]]; then
        echo "Invalid PE header offset in $filename" >&2
        return 1
    fi
    machine=$(od -An -tx1 -j "$start" -N 6 "$filename" | tr -d '[:space:]') || return 1
    case "$host:$machine" in
        windows-x64:504500006486|windows-arm64:5045000064aa) return 0 ;;
        *)
            echo "Unexpected executable machine $machine for $host in $filename" >&2
            return 1
            ;;
    esac
}

# Select the native compiler and archiver before admitting any provider input.
# Do not accept a cross compiler or a translated shell as architecture proof.
binding_tools() {
    local requested=$1 machine host tool
    case "$(uname -s)" in
        Linux)
            cxx=/usr/bin/c++
            archiver=/usr/bin/ar
            case "$(uname -m)" in
                x86_64) host=linux-x64 ;;
                aarch64) host=linux-arm64 ;;
                *) return 1 ;;
            esac
            ;;
        Darwin)
            # Keep the provider, binding and witness objects at the same
            # deployment level as the installed macOS link SDK.
            export MACOSX_DEPLOYMENT_TARGET=11.0
            cxx=/usr/bin/clang++
            archiver=/usr/bin/ar
            if [[ $(/usr/sbin/sysctl -in sysctl.proc_translated) == 1 ]]; then
                echo 'Rosetta cannot qualify a native macOS TLS provider' >&2
                return 1
            fi
            case "$(uname -m)" in
                x86_64) host=macos-x64 ;;
                arm64) host=macos-arm64 ;;
                *) return 1 ;;
            esac
            ;;
        MINGW*|MSYS*|CLANGARM64*)
            cxx=${PIPELANG_TRANSFER_CXX:?Select the pinned native LLVM-MinGW C++ compiler}
            archiver=${PIPELANG_TRANSFER_AR:?Select the matching llvm-ar}
            # The shell may inherit an emulated process architecture. Read
            # the native kernel's PE machine independently of the toolchain.
            local system_directory
            system_directory=$(cygpath -u -S) || return 1
            native_windows_image "$system_directory/ntoskrnl.exe" "$requested" || return 1
            host=$requested
            ;;
        *) return 1 ;;
    esac
    if [[ "$requested" != "$host" ]]; then
        echo "Selected $requested on native host $host" >&2
        return 1
    fi
    for tool in "$cxx" "$archiver"; do
        if [[ "$tool" != /* || ! -x "$tool" ]]; then
            echo "Missing native tool on $host: $tool" >&2
            return 1
        fi
        if [[ "$host" == windows-* ]]; then
            native_windows_image "$tool" "$host" || return 1
        fi
    done
    machine=$("$cxx" -dumpmachine | tr -d '\r') || return 1
    case "$host:$machine" in
        linux-x64:x86_64-*linux*|linux-arm64:aarch64-*linux*) ;;
        macos-x64:x86_64-apple-darwin*|macos-arm64:arm64-apple-darwin*) ;;
        windows-x64:x86_64-*mingw*|windows-x64:x86_64-*windows-gnu*) ;;
        windows-arm64:aarch64-*mingw*|windows-arm64:aarch64-*windows-gnu*) ;;
        *)
            echo "Unexpected compiler target $machine for $host" >&2
            return 1
            ;;
    esac
    printf 'Native binding tools for %s (%s)\n' "$host" "$machine"
}

# Keep native jq on Windows from translating the manifest and digest lines.
case "$(uname -s)" in
    MINGW*|MSYS*|CLANGARM64*)
        jq() {
            command "${PIPELANG_TLS_JQ:-jq}" -b "$@"
        }
        ;;
esac

if [[ $(uname -s) == Darwin ]]; then
    jq() {
        command "${PIPELANG_TLS_JQ:-jq}" "$@"
    }

    # Apple ships shasum. Keep the producer inventory identical to GNU output.
    sha256sum() {
        if [[ $# == 0 ]]; then
            /usr/bin/shasum -a 256
        else
            /usr/bin/shasum -a 256 "$@"
        fi
    }
fi
