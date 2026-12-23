#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Select the native compiler and archiver before admitting any provider input.
# Do not accept a cross compiler or a translated shell as architecture proof.
binding_tools() {
    local requested=$1 machine host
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
        MINGW*|MSYS*)
            cxx=${PIPELANG_TRANSFER_CXX:?Select the pinned native LLVM-MinGW C++ compiler}
            archiver=${PIPELANG_TRANSFER_AR:?Select the matching llvm-ar}
            case "${PROCESSOR_ARCHITEW6432:-${PROCESSOR_ARCHITECTURE:-}}" in
                AMD64) host=windows-x64 ;;
                ARM64) host=windows-arm64 ;;
                *) return 1 ;;
            esac
            ;;
        *) return 1 ;;
    esac
    [[ "$cxx" == /* && "$archiver" == /* && -x "$cxx" && -x "$archiver" ]] || return 1
    [[ "$requested" == "$host" ]] || return 1
    machine=$("$cxx" -dumpmachine) || return 1
    case "$host:$machine" in
        linux-x64:x86_64-*linux*|linux-arm64:aarch64-*linux*) ;;
        macos-x64:x86_64-apple-darwin*|macos-arm64:arm64-apple-darwin*) ;;
        windows-x64:x86_64-*mingw*|windows-x64:x86_64-*windows-gnu*) ;;
        windows-arm64:aarch64-*mingw*|windows-arm64:aarch64-*windows-gnu*) ;;
        *) return 1 ;;
    esac
    printf 'Native binding tools for %s (%s)\n' "$host" "$machine"
}

# Keep native jq on Windows from translating the manifest and digest lines.
case "$(uname -s)" in
    MINGW*|MSYS*)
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
