#!/usr/bin/env bash
set -euo pipefail

: "${PIPELANG_TLS_SDK_PREFIX:?Select an installed PipeLangModel SDK}"
: "${PIPELANG_TLS_RUNNER_SHA256:?Pin the installed containment runner}"
: "${PIPELANG_TLS_OPENSSL_ROOT:?Select the pinned OpenSSL installation}"
: "${PIPELANG_TLS_OPENSSL_SSL_SHA256:?Pin the static libssl archive}"
: "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:?Pin the static libcrypto archive}"
: "${PIPELANG_TLS_STREAM_PROOF:?Select a fresh absolute proof directory}"
version="${PIPELANG_TLS_OPENSSL_VERSION:-3.5.10}"
byte_streams="${PIPELANG_TLS_WITH_BYTE_STREAMS:-OFF}"
runner="$PIPELANG_TLS_SDK_PREFIX/bin/pipelang-contained"
proof="$PIPELANG_TLS_STREAM_PROOF"
[[ "$proof" == /* && "$PIPELANG_TLS_SDK_PREFIX" == /* && "$PIPELANG_TLS_OPENSSL_ROOT" == /* ]]
[[ "$(uname -sm)" == "Linux x86_64" ]]
printf '%s  %s\n' "$PIPELANG_TLS_RUNNER_SHA256" "$runner" | sha256sum -c -

if [[ "${1:-}" != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 300 -- \
        /usr/bin/env PIPELANG_TLS_SDK_PREFIX="$PIPELANG_TLS_SDK_PREFIX" \
        PIPELANG_TLS_RUNNER_SHA256="$PIPELANG_TLS_RUNNER_SHA256" \
        PIPELANG_TLS_OPENSSL_ROOT="$PIPELANG_TLS_OPENSSL_ROOT" \
        PIPELANG_TLS_OPENSSL_VERSION="$version" \
        PIPELANG_TLS_WITH_BYTE_STREAMS="$byte_streams" \
        PIPELANG_TLS_OPENSSL_SSL_SHA256="$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
        PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
        PIPELANG_TLS_STREAM_PROOF="$proof" /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?Verified containment is required}"
mkdir "$proof/units"
unit() {
    local name="$1"
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 90 -- "$@"
}

module="$PWD/modules/tls/openssl"
script_directory="$(cd -- "$(dirname -- "$0")" && pwd)"
unit credentials /bin/bash "$script_directory/create-credentials.sh" "$proof/credentials"
unit copy-consumer /usr/bin/cp -r "$module/tests/consumer" "$proof/consumer"
sdk_cmake=(
    "-DOPENSSL_ROOT_DIR=$PIPELANG_TLS_OPENSSL_ROOT"
    "-DCMAKE_PREFIX_PATH=$proof/sdk;$PIPELANG_TLS_SDK_PREFIX"
)
unit configure /usr/bin/cmake -S "$module" -B "$proof/build" "${sdk_cmake[@]}" \
    "-DCMAKE_INSTALL_PREFIX=$proof/sdk" "-DPIPELANG_TLS_OPENSSL_VERSION=$version" \
    "-DPIPELANG_TLS_WITH_BYTE_STREAMS=$byte_streams" \
    "-DPIPELANG_TLS_OPENSSL_SSL_SHA256=$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
    "-DPIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
unit build /usr/bin/cmake --build "$proof/build" --parallel 1
unit install /usr/bin/cmake --install "$proof/build"
unit configure-consumer /usr/bin/cmake -S "$proof/consumer" -B "$proof/consumer-build" "${sdk_cmake[@]}"
unit build-consumer /usr/bin/cmake --build "$proof/consumer-build" --parallel 1
unit verify-consumer "$proof/consumer-build/tls-stream-contract" "$proof/credentials" "$version"
unit reject-drift /bin/bash "$script_directory/verify-digest-refusal.sh" "$proof" "${sdk_cmake[@]}"

sanitizers=(-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined\ -fno-omit-frame-pointer\ -fno-pie\ -g1
    -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined\ -no-pie)
unit configure-sanitized /usr/bin/cmake -S "$module" -B "$proof/sanitized-build" "${sdk_cmake[@]}" \
    "${sanitizers[@]}" "-DCMAKE_INSTALL_PREFIX=$proof/sanitized-sdk" "-DPIPELANG_TLS_OPENSSL_VERSION=$version" \
    "-DPIPELANG_TLS_WITH_BYTE_STREAMS=$byte_streams" \
    "-DPIPELANG_TLS_OPENSSL_SSL_SHA256=$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
    "-DPIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
unit build-sanitized /usr/bin/cmake --build "$proof/sanitized-build" --parallel 1
unit install-sanitized /usr/bin/cmake --install "$proof/sanitized-build"
unit configure-sanitized-consumer /usr/bin/cmake -S "$proof/consumer" -B "$proof/sanitized-consumer" \
    "-DOPENSSL_ROOT_DIR=$PIPELANG_TLS_OPENSSL_ROOT" "-DCMAKE_PREFIX_PATH=$proof/sanitized-sdk;$PIPELANG_TLS_SDK_PREFIX" \
    "${sanitizers[@]}"
unit build-sanitized-consumer /usr/bin/cmake --build "$proof/sanitized-consumer" --parallel 1
unit verify-sanitized-consumer /usr/bin/env ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    "$proof/sanitized-consumer/tls-stream-contract" "$proof/credentials" "$version"
