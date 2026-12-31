#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# shellcheck disable=SC2154
stage_link_sdk() {
    local link="$proof/link-sdk"
    if [[ "$target" == macos-* ]]; then
        unit link-sdk "$shell" workflows/native.debug/assets/scripts/stage-macos-link-sdk.sh \
            "$runtime/libpipelang_native_app_runtime.a" "$tool" "$link"
        options=(--linker "$(/usr/bin/xcrun --sdk macosx --find ld)"
            --macos-sysroot "$(/usr/bin/xcrun --sdk macosx --show-sdk-path)"
            --macos-sdk-version "$(/usr/bin/xcrun --sdk macosx --show-sdk-version)"
            --dsymutil "$(/usr/bin/xcrun --sdk macosx --find dsymutil)")
    else
        unit link-sdk "$shell" "$scripts/windows-link-sdk.sh" "$runtime" "$tool" "$link" "$target"
        options=(--linker "$(dirname "$cxx")/ld.lld.exe")
    fi
    options+=(--llvm-clang "$cxx" --target "$target" --profile release --link-sdk "$link"
        --link-sdk-sha256 "$(digest "$link/link-sdk.json")")
}

compile_peer() {
    local entry=$1 name=$2 dependency=$3
    local project="$proof/$entry"
    mkdir -p "$project/src"
    cp "$assets/handoff/$entry.pipe" "$project/src/"
    unit "compile-$name" "$client" build --project-root "$project" --project-entry "$entry.pipe" \
        --entry "NativeProof.TlsHandoff.$entry.Run" --source-libraries "$proof/references.json" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin" \
        --native-dependencies "$dependency" --native-dependencies-sha256 "$(digest "$dependency")" \
        --target-capabilities native,host,network,synchronization,filesystem \
        "${options[@]}" --output "$proof/$name$suffix"
}

qualify_peers() {
    local source scenario
    local library="$proof/provider/libwitness.a"
    local dependency="$proof/provider/native.json"
    local async_dependency="$proof/provider/async-native.json"
    local objects=() flags=(-O2) options=()
    stage_link_sdk
    if [[ $provider == openssl ]]; then
        unit comparison-consumer "$shell" "$scripts/comparison-consumer.sh" \
            "$sdk" "$proof" "$pin" "$suffix" "${options[@]}"
    fi
    unit production-consumer "$shell" "$scripts/stage-production.sh" \
        "$sdk" "$proof" "$production" "$pin" "$suffix" "${options[@]}"

    if [[ $provider == rustls ]]; then
        flags+=(-DPIPELANG_TLS_TEST_RUSTLS "-I$proof/tls-build/include")
    fi
    for source in ListenerReady CompletedResourceReply CancelledUpgradeReply DigestAdmission; do
        unit "witness-$source" "$cxx" -std=c++20 -Wall -Wextra -Werror "-I$sdk/include" \
            "${flags[@]}" -c "$assets/handoff/$source.cpp" -o "$proof/$source.o"
        objects+=("$proof/$source.o")
    done
    unit witnesses "$archiver" rcs "$library" "${objects[@]}"
    jq --arg digest "$(digest "$library")" '.archives |=
        [{path:"libwitness.a",sha256:$digest,operations:["tls_witness_listening","tls_witness_cancelled_reply",
          "tls_witness_publish_reader","tls_witness_completed_read","tls_witness_wait_until",
          "tls_witness_digest_owners"]}] + .' "$production" |
        bash "$scripts/provider-services.sh" "$production" > "$dependency"
    jq '.nonblocking_operations += ["tls_witness_listening"]' "$dependency" > "$async_dependency"
    jq -n --arg digest "$pin" '{
        protocol:"pipelang.source-library-references.v1",
        libraries:(["PipeLang.Networking","PipeLang.Native","PipeLang.Tls"] |
            map({sdk_library:.,sdk_manifest_sha256:$digest}))
    }' > "$proof/references.json"
    compile_peer AsyncEntry async-peers "$async_dependency"
    compile_peer Entry peers "$dependency"
    for scenario in mismatch malformed exchange accept-timeout accept-cancel read-timeout close-timeout; do
        unit "async-$scenario" "$shell" "$scripts/async-handoff-peers.sh" \
            "$proof/async-peers$suffix" "$proof/credentials" "$scenario"
    done
    for scenario in exact wrong-ip untrusted-server missing-client untrusted-client ownership stall; do
        unit "sync-$scenario" "$shell" "$scripts/handoff-peers.sh" "$proof/peers$suffix" \
            "$proof/credentials" "$scenario"
    done
    # Reopen the provider after every negative scenario in the same relocated tree.
    unit reuse "$shell" "$scripts/async-handoff-peers.sh" \
        "$proof/async-peers$suffix" "$proof/credentials" exchange
}
