#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
trace=$1
shift

# Resolve the few non-system tools before discarding the developer PATH.
# Never expose a directory just because it also contains jq or rustup.
PIPELANG_TLS_JQ=$(type -P jq)
export PIPELANG_TLS_JQ
if [[ "$1" == */portable-build-inputs.sh ]]; then
    case "${PIPELANG_TLS_PROVIDER:?}" in
        openssl)
            PIPELANG_TLS_MAKE=$(type -P make || true)
            export PIPELANG_TLS_MAKE
            ;;
        rustls)
            PIPELANG_TLS_RUSTUP=$(type -P rustup || true)
            export PIPELANG_TLS_RUSTUP
            ;;
    esac
fi
case "$(uname -s)" in
    Darwin)
        export PATH=/usr/bin:/bin:/usr/sbin:/sbin
        ;;
    MINGW*|MSYS*)
        export MSYS2_ARG_CONV_EXCL='/CN='
        compiler_bin=$(dirname "${PIPELANG_TRANSFER_CXX:?}")
        system_bin=$(cygpath -u "${SYSTEMROOT:?}/System32")
        export PATH="$compiler_bin:/usr/bin:/bin:$system_bin"
        ;;
    *) exit 2 ;;
esac
unset CMAKE CTEST CPACK CMAKE_GENERATOR CMAKE_TOOLCHAIN_FILE
for forbidden in cmake ctest cpack; do
    if command -v "$forbidden" >/dev/null; then
        echo "Unexpected $forbidden on the native provider PATH" >&2
        exit 1
    fi
done

# Capture the binding shell, compiler diagnostics and build recipes together.
# Credential creation and application traffic never enter this trace.
printf 'Native provider PATH=%s\n' "$PATH" > "$trace"
if ! /bin/bash -x "$@" >> "$trace" 2>&1; then
    tail -n 35 "$trace" >&2
    exit 1
fi
