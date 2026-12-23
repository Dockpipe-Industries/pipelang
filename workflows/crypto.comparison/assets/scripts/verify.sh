#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C

case "$(uname -sm)" in
    'Linux x86_64') target=linux-x64 ;;
    'Linux aarch64') target=linux-arm64 ;;
    *) echo 'Standalone OpenSSL qualification requires native Linux' >&2; exit 1 ;;
esac

sdk=${PIPELANG_CRYPTO_SDK_PREFIX:?}
runner="$sdk/bin/pipelang-contained"
proof=${PIPELANG_COMPARISON_PROOF:?}
archive=${PIPELANG_COMPARISON_ARCHIVE:?}
include=${PIPELANG_COMPARISON_INCLUDE:?}

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}

[[ "$proof" == /* && "$proof/" != "$PWD/"* ]]
test "$(digest "$runner")" = "${PIPELANG_CRYPTO_RUNNER_SHA256:?}"
selected=(/usr/bin/env)
for variable in PIPELANG_CRYPTO_SDK_PREFIX PIPELANG_CRYPTO_SDK_SHA256 PIPELANG_CRYPTO_RUNNER_SHA256 \
    PIPELANG_CRYPTO_LINK_SDK PIPELANG_CRYPTO_LINK_SDK_SHA256 PIPELANG_CRYPTO_LLC PIPELANG_CRYPTO_LINKER \
    PIPELANG_COMPARISON_PROOF PIPELANG_COMPARISON_ARCHIVE PIPELANG_COMPARISON_ARCHIVE_SHA256 \
    PIPELANG_COMPARISON_INCLUDE PIPELANG_COMPARISON_INCLUDE_SHA256; do
    selected+=("$variable=${!variable}")
done

if [[ ${1:-} != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 180 -- \
        "${selected[@]}" /bin/bash "$0" --inside
fi
: "${CONTAINED_JOB_SLICE:?Verified containment is required}"

if [[ ${2:-} != --unit ]]; then
    exec "$runner" unit --output "$proof/verification" --estate "$proof" --timeout 150 -- \
        "${selected[@]}" /bin/bash "$0" --inside --unit
fi

manifest="$sdk/share/pipelang-model/sdk-manifest.json"
test "$(digest "$manifest")" = "$PIPELANG_CRYPTO_SDK_SHA256"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$PIPELANG_CRYPTO_SDK_SHA256"

mkdir -p "$proof/install/lib" "$proof/install/share" "$proof/consumer/src"
cp "$archive" "$proof/install/lib/libcrypto.a"
test "$(digest "$proof/install/lib/libcrypto.a")" = "$PIPELANG_COMPARISON_ARCHIVE_SHA256"
cp -R "$include" "$proof/include"
(
    cd "$proof/include"
    test -z "$(find . ! -type d ! -type f -print -quit)"
    find . -type f -print0 | sort -z | xargs -0 sha256sum
) > "$proof/headers.sha256"
test "$(digest "$proof/headers.sha256")" = "$PIPELANG_COMPARISON_INCLUDE_SHA256"

/usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror \
    "-I$sdk/include" "-I$proof/include" -c modules/crypto-stream/native-binding/DigestComparison.cpp \
    -o "$proof/comparison.o"
/usr/bin/nm -u "$proof/comparison.o" | grep -E ' U CRYPTO_memcmp$'
/usr/bin/ar rcs "$proof/install/lib/libcomparison.a" "$proof/comparison.o"
cp -R modules/crypto-stream/comparison "$proof/install/share/"
jq -n --arg target "$target" --arg binding "$(digest "$proof/install/lib/libcomparison.a")" \
    --arg crypto "$PIPELANG_COMPARISON_ARCHIVE_SHA256" '{
        abi: "pipelang.native-dependency.v1",
        target: $target,
        archives: [
            {path: "libcomparison.a", sha256: $binding, operations: ["digest_equal_256"]},
            {path: "libcrypto.a", sha256: $crypto, operations: []}
        ]
    }' > "$proof/install/lib/native.json"

mv "$proof/install" "$proof/relocated"
package="$proof/relocated"
library="$package/share/comparison"
dependencies="$package/lib/native.json"

/usr/bin/c++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror \
    "-I$sdk/include" tests/crypto-comparison/ProviderCancellation.cpp \
    "$package/lib/libcomparison.a" "$package/lib/libcrypto.a" \
    -Wl,--wrap=CRYPTO_memcmp -pthread -ldl -o "$proof/provider-cancellation"
"$proof/provider-cancellation"

cp tests/crypto-comparison/Entry.pipe "$proof/consumer/src/"
jq -n --arg sdk "$PIPELANG_CRYPTO_SDK_SHA256" --arg library "$library" \
    --arg pin "$(digest "$library/library.json")" '{
        protocol: "pipelang.source-library-references.v1",
        libraries: [
            {sdk_library: "PipeLang.Native", sdk_manifest_sha256: $sdk},
            {root: $library, descriptor: "library.json", sha256: $pin}
        ]
    }' > "$proof/libraries.json"

for entry in Run Cancel; do
    /usr/bin/env PATH=/no-compiler "$sdk/bin/pipelang" build \
        --project-root "$proof/consumer" --project-entry Entry.pipe \
        --source-libraries "$proof/libraries.json" --entry "ComparisonProof.Entry.$entry" --profile release \
        --target "$target" --llc "$PIPELANG_CRYPTO_LLC" --linker "$PIPELANG_CRYPTO_LINKER" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$PIPELANG_CRYPTO_SDK_SHA256" \
        --link-sdk "$PIPELANG_CRYPTO_LINK_SDK" --link-sdk-sha256 "$PIPELANG_CRYPTO_LINK_SDK_SHA256" \
        --native-dependencies "$dependencies" --native-dependencies-sha256 "$(digest "$dependencies")" \
        --output "$proof/$entry"
    /usr/bin/nm "$proof/$entry" | grep -E ' [Tt] CRYPTO_memcmp$'
done

test "$("$proof/Run")" = 0
test "$("$proof/Cancel" --cancel-body-after-ms=100)" = 0
sha256sum "$manifest" "$dependencies" "$library/library.json" "$proof/Run" "$proof/Cancel" "$proof/provider-cancellation" > "$proof/qualified.sha256"
echo "Digest comparison, malformed inputs, recovery and cancellation passed"
