#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0

# The legacy integer entry writes one result line. Inspect the bytes before
# shell command substitution can remove line endings or embedded NULs.
check_peer_result() {
    local bytes
    bytes=$(od -An -tx1 -N16 | tr -d '[:space:]')
    if [[ "$bytes" == 300a ]]; then
        return 0
    fi
    case "$(uname -s)" in
        MINGW*|MSYS*|CLANGARM64*)
            # The Windows CRT can write CRLF when stdout is a text stream.
            if [[ "$bytes" == 300d0a ]]; then
                return 0
            fi
            ;;
    esac
    printf 'Expected a single zero result line, got bytes %s\n' "${bytes:-<empty>}" >&2
    return 1
}

run_peer_result() {
    local status
    if "$@" > peer-result.stdout; then
        check_peer_result < peer-result.stdout
    else
        status=$?
        printf 'TLS peer exited with status %s before returning its result\n' "$status" >&2
        return "$status"
    fi
}
