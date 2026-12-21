#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_TLS_SDK_PREFIX:?Select the integrated SDK install}"
: "${PIPELANG_TLS_SDK_SHA256:?Pin the SDK manifest}"
: "${PIPELANG_TLS_RUNNER_SHA256:?Pin the installed containment runner}"
: "${PIPELANG_TLS_LLC:?Select the absolute llc executable}"
: "${PIPELANG_TLS_STREAM_PROOF:?Select the absolute proof directory}"

proof="$PIPELANG_TLS_STREAM_PROOF"
sdk="$PIPELANG_TLS_SDK_PREFIX"
runner="$sdk/bin/pipelang-contained"
tool="$sdk/bin/pipelang-sdk-tool"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
assets="$PWD/workflows/tls.stream/assets"
provider="${PIPELANG_TLS_PROVIDER:-openssl}"
linker=/usr/bin/ld
case "$provider" in
    openssl)
        : "${PIPELANG_TLS_OPENSSL_ROOT:?Select the pinned OpenSSL 3.5.10 prefix}"
        : "${PIPELANG_TLS_OPENSSL_SSL_SHA256:?Pin the libssl archive}"
        : "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:?Pin the libcrypto archive}"
        ;;
    rustls)
        linker="${PIPELANG_TLS_RUSTLS_LINKER:?Select an absolute LLVM ld.lld executable}"
        : "${PIPELANG_TLS_RUSTLS_LINKER_SHA256:?Pin the LLVM linker}"
        [[ "$linker" == /* ]]
        printf '%s  %s\n' "$PIPELANG_TLS_RUSTLS_LINKER_SHA256" "$linker" | sha256sum --check --status
        : "${PIPELANG_TLS_RUSTLS_PREFIX:?Select and pin the installed dependency}"
        : "${PIPELANG_TLS_CRYPTO_PREFIX:?Select and pin the installed dependency}"
        : "${PIPELANG_TLS_RUSTLS_SUMS_SHA256:?Select and pin the installed dependency}"
        : "${PIPELANG_TLS_CRYPTO_SUMS_SHA256:?Select and pin the installed dependency}"
        if [[ -n "${PIPELANG_TLS_MCP_ARCHIVE:-}" ]]; then
            printf '%s\n' 'Catalog replay requires the OpenSSL handoff lane' >&2
            exit 2
        fi
        ;;
    *) printf "Unknown TLS provider: %s\n" "$provider" >&2; exit 2 ;;
esac
[[ "$proof" == /* && "$proof/" != "$PWD/"* ]]
case "$(uname -sm)" in
    "Linux x86_64") target=linux-x64 ;;
    "Linux aarch64") target=linux-arm64 ;;
    *) exit 2 ;;
esac
printf '%s  %s\n' "$PIPELANG_TLS_RUNNER_SHA256" "$runner" | sha256sum --check --status

if [[ "${1:-}" != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 300 -- \
        /usr/bin/env PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_SDK_SHA256="$PIPELANG_TLS_SDK_SHA256" \
        PIPELANG_TLS_RUNNER_SHA256="$PIPELANG_TLS_RUNNER_SHA256" \
        PIPELANG_TLS_PROVIDER="$provider" \
        PIPELANG_TLS_RUSTLS_LINKER="${PIPELANG_TLS_RUSTLS_LINKER:-}" \
        PIPELANG_TLS_RUSTLS_LINKER_SHA256="${PIPELANG_TLS_RUSTLS_LINKER_SHA256:-}" \
        PIPELANG_TLS_OPENSSL_ROOT="${PIPELANG_TLS_OPENSSL_ROOT:-}" \
        PIPELANG_TLS_OPENSSL_SSL_SHA256="${PIPELANG_TLS_OPENSSL_SSL_SHA256:-}" \
        PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:-}" \
        PIPELANG_TLS_RUSTLS_PREFIX="${PIPELANG_TLS_RUSTLS_PREFIX:-}" \
        PIPELANG_TLS_CRYPTO_PREFIX="${PIPELANG_TLS_CRYPTO_PREFIX:-}" \
        PIPELANG_TLS_RUSTLS_SUMS_SHA256="${PIPELANG_TLS_RUSTLS_SUMS_SHA256:-}" \
        PIPELANG_TLS_CRYPTO_SUMS_SHA256="${PIPELANG_TLS_CRYPTO_SUMS_SHA256:-}" \
        PIPELANG_TLS_LLC="$PIPELANG_TLS_LLC" PIPELANG_TLS_STREAM_PROOF="$proof" \
        PIPELANG_TLS_MCP_ARCHIVE="${PIPELANG_TLS_MCP_ARCHIVE:-}" PIPELANG_TLS_MCP_CLI="${PIPELANG_TLS_MCP_CLI:-}" /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?Native containment is required}"
mkdir "$proof/units"
unit() {
    local name="$1"
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 90 -- "$@"
}

# Compute the SHA-256 digest using the available platform utility.
digest() { sha256sum "$1" | cut -d ' ' -f 1; }
inventory_pin() {
    local prefix="$1" relative="$2"
    awk -v entry="$relative" '$2 == entry {print $1}' "$prefix/SHA256SUMS"
}
unit verify-sdk "$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$PIPELANG_TLS_SDK_SHA256"
unit credentials /bin/bash "$assets/scripts/create-credentials.sh" "$proof/credentials"
credentials="$proof/credentials"
unit expected-digest /bin/bash "$assets/scripts/create-stream-digest.sh" "$credentials"

unit witness /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror \
    "-I$sdk/include" -c "$assets/handoff/ListenerReady.cpp" -o "$proof/witness.o"
unit witness-cancel /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror \
    "-I$sdk/include" -c "$assets/handoff/CancelledUpgradeReply.cpp" -o "$proof/cancel-witness.o"
unit witness-completed /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror \
    "-I$sdk/include" -c "$assets/handoff/CompletedResourceReply.cpp" -o "$proof/completed-witness.o"
mkdir -p "$proof/provider" "$proof/project/src"
if [[ "$provider" == openssl ]]; then
    unit configure /usr/bin/cmake -S "$PWD/modules/tls/openssl" -B "$proof/tls-build" \
        "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_INSTALL_PREFIX=$proof/tls-sdk" \
        "-DOPENSSL_ROOT_DIR=$PIPELANG_TLS_OPENSSL_ROOT" -DPIPELANG_TLS_WITH_NATIVE_BINDING=ON -DPIPELANG_TLS_WITH_BYTE_STREAMS=ON \
        "-DPIPELANG_TLS_OPENSSL_SSL_SHA256=$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
        "-DPIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
    unit build /usr/bin/cmake --build "$proof/tls-build" --parallel 1
    unit install /usr/bin/cmake --install "$proof/tls-build"
    unit stage-tls /usr/bin/cp "$proof/tls-sdk/lib/libpipelang_tls.a" "$proof/tls-sdk/lib/libpipelang_tls_native.a" \
        "$proof/tls-sdk/lib/libpipelang_tls_byte_streams.a" "$proof/provider/"
    unit stage-shared-stream /usr/bin/cp "$sdk/share/pipelang-model/native/byte-streams/libpipelang_byte_streams.a" "$proof/provider/"
    unit stage-openssl /usr/bin/cp "$PIPELANG_TLS_OPENSSL_ROOT/lib/libssl.a" "$PIPELANG_TLS_OPENSSL_ROOT/lib/libcrypto.a" "$proof/provider/"
    test "$(digest "$proof/provider/libssl.a")" == "$PIPELANG_TLS_OPENSSL_SSL_SHA256"
    test "$(digest "$proof/provider/libcrypto.a")" == "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"

    jq -n \
        --arg target "$target" --arg native "$(digest "$proof/provider/libpipelang_tls_native.a")" \
        --arg tls "$(digest "$proof/provider/libpipelang_tls.a")" \
        --arg streams "$(digest "$proof/provider/libpipelang_tls_byte_streams.a")" \
        --arg shared "$(digest "$proof/provider/libpipelang_byte_streams.a")" \
        --arg ssl "$PIPELANG_TLS_OPENSSL_SSL_SHA256" --arg crypto "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" '{
            abi: "pipelang.native-dependency.v1",
            target: $target,
            nonblocking_operations: ["tls_abort"],
            archives: [
                {path: "libpipelang_tls_native.a", sha256: $native,
                    operations: ["tls_prepare_server", "tls_connect", "tls_accept", "tls_read", "tls_write", "tls_close", "tls_abort", "tls_digest"]},
                {path: "libpipelang_tls.a", sha256: $tls, operations: []},
                {path: "libpipelang_tls_byte_streams.a", sha256: $streams, operations: []},
                {path: "libpipelang_byte_streams.a", sha256: $shared, operations: []},
                {path: "libssl.a", sha256: $ssl, operations: []},
                {path: "libcrypto.a", sha256: $crypto, operations: []}
            ]
        }' > "$proof/openssl-native.json"
    if [[ "$target" == linux-x64 ]]; then
        unit stage-transfer /usr/bin/env \
            PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_STREAM_PROOF="$proof" \
            PIPELANG_TLS_OPENSSL_ROOT="$PIPELANG_TLS_OPENSSL_ROOT" \
            PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
            /bin/bash "$assets/scripts/stage-transfer.sh"
        unit build-ipv4-contract /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror "-I$sdk/include" \
            "$assets/handoff/ResolveIpv4.cpp" "$proof/provider/libPlatform.a" \
            "$runtime/libpipelang_native_app_runtime.a" -pthread -o "$proof/resolve-ipv4"
        unit check-ipv4-contract "$proof/resolve-ipv4"
    fi
    provider_manifest="$proof/openssl-native.json"
else
    rustls="$PIPELANG_TLS_RUSTLS_PREFIX"
    crypto="$PIPELANG_TLS_CRYPTO_PREFIX"
    test "$(digest "$rustls/SHA256SUMS")" == "$PIPELANG_TLS_RUSTLS_SUMS_SHA256"
    test "$(digest "$crypto/SHA256SUMS")" == "$PIPELANG_TLS_CRYPTO_SUMS_SHA256"
    unit verify-rustls /usr/bin/env -C "$rustls" /usr/bin/sha256sum --check --strict SHA256SUMS
    unit verify-crypto /usr/bin/env -C "$crypto" /usr/bin/sha256sum --check --strict SHA256SUMS
    unit configure /usr/bin/cmake -S "$PWD/modules/tls/rustls/native-binding" -B "$proof/tls-build" \
        "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_INSTALL_PREFIX=$proof/tls-sdk" \
        "-DPIPELANG_TLS_RUSTLS_PREFIX=$rustls" "-DPIPELANG_TLS_CRYPTO_PREFIX=$crypto" \
        "-DPIPELANG_TLS_RUSTLS_HEADER_SHA256=$(inventory_pin "$rustls" include/rustls.h)" \
        "-DPIPELANG_TLS_RUSTLS_ARCHIVE_SHA256=$(inventory_pin "$rustls" lib/librustls_ffi.a)" \
        "-DPIPELANG_TLS_CRYPTO_HEADER_SHA256=$(inventory_pin "$crypto" include/pipelang_crypto.h)" \
        "-DPIPELANG_TLS_CRYPTO_STREAM_HEADER_SHA256=$(inventory_pin "$crypto" include/pipelang_crypto_stream.h)" \
        "-DPIPELANG_TLS_CRYPTO_ARCHIVE_SHA256=$(inventory_pin "$crypto" lib/libpipelang_crypto.a)"
    unit build /usr/bin/cmake --build "$proof/tls-build" --parallel 1
    unit install /usr/bin/cmake --install "$proof/tls-build"
    installed="$proof/tls-sdk/lib/pipelang/tls-rustls"
    unit stage-rustls /usr/bin/cp "$installed/"*.a "$proof/provider/"
    provider_manifest="$installed/native-$(digest "$installed/native.json").json"
fi

digest_witness_flags=()
if [[ "$provider" == rustls ]]; then
    digest_witness_flags=(-DPIPELANG_TLS_TEST_RUSTLS "-I$crypto/include")
fi
unit witness-digest /usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Werror "-I$sdk/include" \
    "${digest_witness_flags[@]}" -c "$assets/handoff/DigestAdmission.cpp" -o "$proof/digest-witness.o"
unit archive /usr/bin/ar rcs "$proof/provider/libwitness.a" "$proof/witness.o" "$proof/cancel-witness.o" \
    "$proof/completed-witness.o" "$proof/digest-witness.o"
dependency="$proof/provider/native.json"
jq --arg witness "$(digest "$proof/provider/libwitness.a")" '.archives |=
    [{path: "libwitness.a", sha256: $witness, operations: ["tls_witness_listening", "tls_witness_cancelled_reply",
             "tls_witness_publish_reader", "tls_witness_completed_read", "tls_witness_wait_until", "tls_witness_digest_owners"]}] + .' \
    "$provider_manifest" > "$dependency"
async_dependency="$proof/provider/async-native.json"
jq '.nonblocking_operations += ["tls_witness_listening"]' "$dependency" > "$async_dependency"

jq -n --arg pin "$PIPELANG_TLS_SDK_SHA256" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [
        {sdk_library: "PipeLang.Networking", sdk_manifest_sha256: $pin},
        {sdk_library: "PipeLang.Native", sdk_manifest_sha256: $pin},
        {sdk_library: "PipeLang.Tls", sdk_manifest_sha256: $pin}
    ]
}' > "$proof/references.json"
cp "$assets/handoff/Entry.pipe" "$proof/project/src/Entry.pipe"
printf '%s\n' /usr/bin/c++ > "$proof/cxx"
unit link-sdk /bin/bash "$PWD/workflows/native.debug/assets/scripts/stage-runtime-sdk.sh" \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" "$proof/link-sdk" "$proof/cxx" "$tool"
if [[ "$provider" == openssl ]]; then
    unit installed-binding /bin/bash "$PWD/workflows/native.debug/assets/scripts/verify-installed-binding.sh" \
        "$sdk" "$proof/link-sdk" "$PIPELANG_TLS_LLC" /usr/bin/c++ "$proof/installed-binding"
fi
compile() {
    local name="$1" project="$2" entry="$3" output="$4" dependencies="$5"
    unit "$name" /usr/bin/env PATH=/no-compiler "$sdk/bin/pipelang" build \
        --project-root "$project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$PIPELANG_TLS_SDK_SHA256" \
        --entry "$entry" --profile release --target "$target" --llc "$PIPELANG_TLS_LLC" \
        --linker "$linker" --link-sdk "$proof/link-sdk" --link-sdk-sha256 "$(<"$proof/link-sdk/link-sdk.sha256")" \
        --native-dependencies "$dependencies" --native-dependencies-sha256 "$(digest "$dependencies")" --output "$output"
}

mkdir -p "$proof/async-project/src"
cp "$assets/handoff/AsyncEntry.pipe" "$proof/async-project/src/Entry.pipe"
compile compile-async "$proof/async-project" NativeProof.TlsHandoff.AsyncEntry.Run "$proof/async-peers" "$async_dependency"
for scenario in mismatch malformed close-timeout exchange unauthenticated accept-timeout accept-cancel handshake-timeout handshake-cancel read-timeout read-cancel; do
    unit "async-$scenario" /bin/bash "$assets/scripts/async-handoff-peers.sh" "$proof/async-peers" "$credentials" "$scenario"
done

for fixture in RejectSynchronousAccept RejectSynchronousWait; do
    rejected_project="$proof/$fixture"
    mkdir -p "$rejected_project/src"
    cp "$assets/handoff/$fixture.pipe" "$rejected_project/src/Entry.pipe"
    if compile "reject-$fixture" "$rejected_project" "NativeProof.TlsHandoff.$fixture.Run" "$proof/rejected" "$async_dependency"; then
        echo "Synchronous operation compiled inside an async call closure ($fixture)" >&2
        exit 1
    fi
done
grep -F 'blocking Tcp calls are forbidden in async methods' "$proof/units/reject-RejectSynchronousAccept.output"
grep -F 'blocking Native.Call is forbidden in async, lock and finally call closures' "$proof/units/reject-RejectSynchronousWait.output"

typed_project="$proof/RejectTypedAsyncHost"
mkdir -p "$typed_project/src"
cp "$assets/handoff/RejectTypedAsyncHost.pipe" "$typed_project/src/Entry.pipe"
if unit reject-typed-async-host "$runtime/pipelang-objectc" \
    --project-root "$typed_project" --project-entry Entry.pipe \
    --entry NativeProof.TlsHandoff.RejectTypedAsyncHost.Run --host-symbol reject_typed_async_host \
    --target "$target" --llc "$PIPELANG_TLS_LLC" --output "$proof/rejected.o"; then
    echo 'A typed async method compiled as a native hosted root' >&2
    exit 1
fi
grep -F 'native async entrypoints require string Result errors' "$proof/units/reject-typed-async-host.output"

compile compile "$proof/project" NativeProof.TlsHandoff.Entry.Run "$proof/peers" "$dependency"
unit peers /bin/bash "$assets/scripts/handoff-peers.sh" "$proof/peers" "$credentials"
unit over-limit /bin/bash "$assets/scripts/handoff-peers.sh" "$proof/peers" "$credentials" over
for scenario in server-only server-only-wrong-ip wrong-ip untrusted-server missing-client untrusted-client ownership stall cancel-upgrade cancel-reply late-progress late-close cancel exact classical-compatible classical-required; do
    unit "scenario-$scenario" /bin/bash "$assets/scripts/handoff-peers.sh" "$proof/peers" "$credentials" "$scenario"
done

for scenario in classical-compatible classical-required; do
    unit "scenario-$scenario-server" /bin/bash "$assets/scripts/handoff-peers.sh" "$proof/peers" "$credentials" \
        "$scenario" external-server
done

if [[ "$provider" == rustls ]]; then
    unit scenario-digest-admission /bin/bash "$assets/scripts/handoff-peers.sh" "$proof/peers" "$credentials" digest-admission
fi

if [[ -n "$PIPELANG_TLS_MCP_ARCHIVE" ]]; then
    : "${PIPELANG_TLS_MCP_CLI:?Select the pinned MCP replay DockPipe CLI}"
    mkdir -p "$proof/catalog-project/src"
    cp "$assets/catalog/CatalogPeer.pipe" "$proof/catalog-project/src/Entry.pipe"
    catalog_dependency="$proof/provider/catalog-native.json"
    jq '.archives |= map(select(.path != "libwitness.a"))' "$dependency" > "$catalog_dependency"
    compile catalog-compile "$proof/catalog-project" NativeProof.HttpsCatalog.CatalogPeer.Run "$proof/catalog-peer" \
        "$catalog_dependency"
    unit catalog /bin/bash "$assets/scripts/catalog.sh" "$proof/catalog-peer" "$credentials" \
        "$PIPELANG_TLS_MCP_CLI" "$PIPELANG_TLS_MCP_ARCHIVE" "$proof/catalog"
fi

native="$PWD/sdk/pipeview/model/native"
unit resource-sanitizer-build /usr/bin/c++ -std=c++20 -g1 -Wall -Wextra -Werror -pthread \
    -fno-pie -no-pie -fsanitize=address,undefined "-I$sdk/include" "-I$native/src" \
    "$assets/handoff/ResourceContracts.cpp" "$native/src/NativeDependencyResources.cpp" -o "$proof/resources"
unit resource-sanitizer /usr/bin/env ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$proof/resources"
