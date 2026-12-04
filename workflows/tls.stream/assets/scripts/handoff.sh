#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_TLS_SDK_PREFIX:?Select the integrated SDK install}"
: "${PIPELANG_TLS_SDK_SHA256:?Pin the SDK manifest}"
: "${PIPELANG_TLS_RUNNER_SHA256:?Pin the installed containment runner}"
: "${PIPELANG_TLS_OPENSSL_ROOT:?Select the pinned OpenSSL 3.5.10 prefix}"
: "${PIPELANG_TLS_OPENSSL_SSL_SHA256:?Pin the libssl archive}"
: "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:?Pin the libcrypto archive}"
: "${PIPELANG_TLS_LLC:?Select the absolute llc executable}"
: "${PIPELANG_TLS_STREAM_PROOF:?Select the absolute proof directory}"

proof="$PIPELANG_TLS_STREAM_PROOF"
sdk="$PIPELANG_TLS_SDK_PREFIX"
runner="$sdk/bin/pipelang-contained"
tool="$sdk/bin/pipelang-sdk-tool"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
assets="$PWD/workflows/tls.stream/assets"
provider="$PIPELANG_TLS_OPENSSL_ROOT/lib"
[[ "$proof" == /* && "$proof/" != "$PWD/"* && "$(uname -sm)" == "Linux x86_64" ]]
printf '%s  %s\n' "$PIPELANG_TLS_RUNNER_SHA256" "$runner" | sha256sum --check --status

if [[ "${1:-}" != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 300 -- \
        /usr/bin/env PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_SDK_SHA256="$PIPELANG_TLS_SDK_SHA256" \
        PIPELANG_TLS_RUNNER_SHA256="$PIPELANG_TLS_RUNNER_SHA256" \
        PIPELANG_TLS_OPENSSL_ROOT="$PIPELANG_TLS_OPENSSL_ROOT" \
        PIPELANG_TLS_OPENSSL_SSL_SHA256="$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
        PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
        PIPELANG_TLS_LLC="$PIPELANG_TLS_LLC" PIPELANG_TLS_STREAM_PROOF="$proof" /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?Native containment is required}"
mkdir "$proof/units"
unit() {
    local name="$1"
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 90 -- "$@"
}

digest() { sha256sum "$1" | cut -d ' ' -f 1; }
unit verify-sdk "$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$PIPELANG_TLS_SDK_SHA256"
unit credentials /bin/bash "$assets/scripts/create-credentials.sh" "$proof/credentials"
credentials="$proof/credentials"

bundle() {
    local role="$1" name="$2" input
    printf '%s' "$role"
    for input in "$credentials/trusted.pem" "$credentials/$name.pem" "$credentials/$name.key"; do
        printf '%08d' "$(stat -c %s "$input")"
        cat "$input"
    done
}
bundle C client > "$credentials/client.bundle"
bundle S server > "$credentials/server.bundle"

unit configure /usr/bin/cmake -S "$PWD/modules/tls/openssl" -B "$proof/tls-build" \
    "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_INSTALL_PREFIX=$proof/tls-sdk" \
    "-DOPENSSL_ROOT_DIR=$PIPELANG_TLS_OPENSSL_ROOT" \
    "-DPIPELANG_TLS_OPENSSL_SSL_SHA256=$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
    "-DPIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
unit build /usr/bin/cmake --build "$proof/tls-build" --parallel 1
unit install /usr/bin/cmake --install "$proof/tls-build"
unit witness /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror \
    "-I$sdk/include" "-I$proof/tls-sdk/include" -c "$assets/handoff/HandshakeWitness.cpp" -o "$proof/witness.o"
mkdir -p "$proof/provider" "$proof/project/src"
unit archive /usr/bin/ar rcs "$proof/provider/libwitness.a" "$proof/witness.o"
unit stage-tls /usr/bin/cp "$proof/tls-sdk/lib/libpipelang_tls.a" "$proof/provider/"
unit stage-openssl /usr/bin/cp "$provider/libssl.a" "$provider/libcrypto.a" "$proof/provider/"
test "$(digest "$proof/provider/libssl.a")" == "$PIPELANG_TLS_OPENSSL_SSL_SHA256"
test "$(digest "$proof/provider/libcrypto.a")" == "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"

dependency="$proof/provider/native.json"
jq -n --arg witness "$(digest "$proof/provider/libwitness.a")" \
    --arg tls "$(digest "$proof/provider/libpipelang_tls.a")" \
    --arg ssl "$PIPELANG_TLS_OPENSSL_SSL_SHA256" --arg crypto "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" '{
        abi: "pipelang.native-dependency.v1",
        target: "linux-x64",
        archives: [
            {path: "libwitness.a", sha256: $witness, operations: ["tls_handshake_witness"]},
            {path: "libpipelang_tls.a", sha256: $tls, operations: []},
            {path: "libssl.a", sha256: $ssl, operations: []},
            {path: "libcrypto.a", sha256: $crypto, operations: []}
        ]
    }' > "$dependency"

jq -n --arg pin "$PIPELANG_TLS_SDK_SHA256" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [
        {sdk_library: "PipeLang.Networking", sdk_manifest_sha256: $pin},
        {sdk_library: "PipeLang.Native", sdk_manifest_sha256: $pin}
    ]
}' > "$proof/references.json"
cp "$assets/handoff/Entry.pipe" "$proof/project/src/Entry.pipe"
printf '%s\n' /usr/bin/c++ > "$proof/cxx"
unit link-sdk /bin/bash "$PWD/workflows/native.debug/assets/scripts/stage-runtime-sdk.sh" \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" "$proof/link-sdk" "$proof/cxx" "$tool"
unit compile /usr/bin/env PATH=/no-compiler "$sdk/bin/pipelang" build \
    --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
    --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$PIPELANG_TLS_SDK_SHA256" \
    --entry NativeProof.TlsHandoff.Entry.Run --profile release --target linux-x64 --llc "$PIPELANG_TLS_LLC" \
    --linker /usr/bin/ld --link-sdk "$proof/link-sdk" --link-sdk-sha256 "$(<"$proof/link-sdk/link-sdk.sha256")" \
    --native-dependencies "$dependency" --native-dependencies-sha256 "$(digest "$dependency")" --output "$proof/peers"
unit peers "$proof/peers" "$credentials/server.bundle" "$credentials/client.bundle"
test "$(<"$proof/units/peers.output")" = 0
