#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use the installed coordinator, checked SDK and the same two provider layouts
# as Linux. Paths presented to the shell use the host Bash path convention.
set -euo pipefail
export LC_ALL=C
scripts="$PWD/workflows/tls.stream/assets/scripts"
assets="$PWD/workflows/tls.stream/assets"
source workflows/tls.stream/assets/scripts/binding-tools.sh

provider=${PIPELANG_TLS_PROVIDER:?Select openssl or rustls}
target=${PIPELANG_TLS_TARGET:?Select the native OS and architecture}
sdk=${PIPELANG_TLS_SDK_PREFIX:?Select the installed SDK}
proof=${PIPELANG_TLS_STREAM_PROOF:?Select a fresh provider proof}
pin=${PIPELANG_TLS_SDK_SHA256:?Pin the installed SDK}
suffix=
shell=/bin/bash
case "$provider" in
    openssl|rustls) ;;
    *) echo "Unsupported TLS provider: $provider" >&2; exit 2 ;;
esac
case "$target" in
    macos-x64|macos-arm64)
        if [[ "$sdk" != "$(cd "$sdk" && pwd -P)" ]]; then
            echo 'Select the physical installed SDK path' >&2
            exit 2
        fi
        ;;
    windows-x64|windows-arm64)
        suffix=.exe
        shell=$(cygpath -m /usr/bin/bash.exe)
        # MSYS translates argv paths for native executables. The nested
        # Bash processes must receive the same POSIX environment paths.
        export MSYS2_ENV_CONV_EXCL='PIPELANG_TLS_;PIPELANG_TRANSFER_'
        export MSYS2_ARG_CONV_EXCL='/CN='
        ;;
    *) echo "Unexpected native TLS target: $target" >&2; exit 2 ;;
esac
if ! binding_tools "$target"; then
    echo "No matching native toolchain for $target/$provider" >&2
    exit 2
fi
export PIPELANG_TRANSFER_CXX="$cxx" PIPELANG_TRANSFER_AR="$archiver"
runner="$sdk/bin/pipelang-contained$suffix"
tool="$sdk/bin/pipelang-sdk-tool$suffix"
client="$sdk/bin/pipelang$suffix"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
digest() {
    sha256sum - < "$1" | cut -d' ' -f1
}
[[ "$sdk" == /* && "$proof" == /* && "$proof/" != "$PWD/"* ]]
[[ $(digest "$runner") == "${PIPELANG_TLS_RUNNER_SHA256:?Pin the installed native coordinator}" ]]
[[ $(digest "$manifest") == "$pin" ]]
if [[ ${1:-} != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 2400 -- \
        "$shell" "$scripts/portable-handoff.sh" --inside
fi

if [[ "$target" == windows-* ]]; then
    : "${PIPELANG_WINDOWS_COORDINATOR:?Windows Job Object required}"
else
    : "${PIPELANG_MACOS_COORDINATOR:?macOS coordinator required}"
fi
mkdir "$proof/units" "$proof/provider"
unit() {
    local name=$1
    shift
    if [[ "$suffix" == .exe && $1 == "$shell" ]]; then
        MSYS2_ARG_CONV_EXCL='*' "$runner" unit --output "$(cygpath -m "$proof/units/$name")" \
            --estate "$(cygpath -m "$proof")" --timeout 900 -- "$shell" \
            -c 'export MSYS2_ARG_CONV_EXCL=/CN=; exec "$@"' portable-unit /bin/bash "${@:2}"
    else
        "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 900 -- "$@"
    fi
}

# Record shell execution separately from the native unit receipt. These
# records cover dispatched commands and the native build recipes.
provider_unit() (
    local name=$1
    shift
    local trace="$proof/units/$name.commands"
    if [[ $1 == /usr/bin/env ]]; then
        shift
        while [[ $1 == *=* ]]; do
            export "${1?}"
            shift
        done
    fi
    [[ $1 == /bin/bash ]]
    shift
    unit "$name" "$shell" "$scripts/audit-binding.sh" "$trace" "$@"
    grep -q '^Native provider PATH=' "$trace"
    grep -q '^+ ' "$trace"
    jq -e '.outcome == "completed" and (.descendants_removed or .sampled_descendants_removed)' \
        "$proof/units/$name.json" >/dev/null
    # Cargo may compile a dependency named cmake. Inspect executable paths
    # and command positions, including nested shell dispatch and make output.
    if grep -Ei '(^[+[:space:]]*|[/\\]|[;&|][[:space:]]*)(cmake|ctest|cpack)([0-9.-]*)(\.exe)?([[:space:]]|$)' "$trace"; then
        echo "Unexpected provider build tool in $trace" >&2
        exit 1
    fi
    jq -n --arg target "$target" --arg provider "$provider" --arg commands "$(digest "$trace")" \
        --arg receipt "$(digest "$proof/units/$name.json")" --arg compiler "$(digest "$cxx")" \
        --arg archiver "$(digest "$archiver")" \
        '{target:$target,provider:$provider,scope:"restricted-path-and-build-commands",commands_sha256:$commands,
          receipt_sha256:$receipt,compiler_sha256:$compiler,archiver_sha256:$archiver}' \
        > "$proof/units/$name.audit.json"
)

unit sdk "$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
if [[ ${PIPELANG_TLS_NATIVE_FIXTURE:-0} == 1 ]]; then
    source workflows/tls.stream/assets/scripts/portable-fixture.sh
    prepare_fixture
fi

if [[ "$provider" == openssl ]]; then
    inputs=("${PIPELANG_TLS_OPENSSL_ROOT:?Select a pinned OpenSSL prefix}"
        "${PIPELANG_TLS_OPENSSL_SSL_SHA256:?Pin libssl}" "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:?Pin libcrypto}"
        "${PIPELANG_TLS_OPENSSL_HEADERS_SHA256:?Pin the OpenSSL header inventory}")
    source workflows/tls.stream/assets/scripts/openssl-transfer.sh
    stage_openssl_transfer
    provider_unit comparison-build /bin/bash "$assets/scripts/comparison-control.sh" \
        "$sdk" "$proof" "$target" "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
    unit comparison-run "$proof/tls-build/comparison-control${suffix:-}"
    printf "Verified %s OpenSSL comparison and cancellation with libcrypto %s\n" "$target" "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
    production="$proof/openssl-native.json"
else
    inputs=("${PIPELANG_TLS_RUSTLS_PREFIX:?Select a pinned Rustls prefix}"
        "${PIPELANG_TLS_RUSTLS_SUMS_SHA256:?Pin the Rustls inventory}"
        "${PIPELANG_TLS_CRYPTO_PREFIX:?Select a pinned crypto prefix}"
        "${PIPELANG_TLS_CRYPTO_SUMS_SHA256:?Pin the crypto inventory}")
    provider_unit stage-rustls /bin/bash "$scripts/build-binding.sh" "$sdk" "$proof" "$target" rustls "${inputs[@]}"
    provider_unit crypto-stream-build /bin/bash "$scripts/crypto-stream-consumer.sh" "$sdk" "$proof" "$target"
    unit crypto-stream-run "$proof/tls-build/crypto-consumer$suffix"
    production="$proof/tls-sdk/lib/pipelang/tls-rustls/native.json"
fi
unit refusals "$shell" "$scripts/check-binding-refusals.sh" "$sdk" "$proof" "$target" "$provider" "${inputs[@]}"
unit credentials "$shell" "$scripts/create-credentials.sh" "$proof/credentials"
unit expected-digest "$shell" "$scripts/create-stream-digest.sh" "$proof/credentials"
source workflows/tls.stream/assets/scripts/portable-peers.sh
qualify_peers
printf 'Completed %s/%s SDK %s provider %s\n' "$target" "$provider" "$pin" "$(digest "$production")"
