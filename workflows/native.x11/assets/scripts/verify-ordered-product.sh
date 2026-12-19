#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
llc=$6
assets=$(cd "$(dirname "$0")/.." && pwd -P)
project="$assets/ordered-product"
native="$sdk/share/pipelang-model/native-application"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)
mkdir -p "$work"
cat > "$work/references.json" <<REFERENCES
{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Numerics","sdk_manifest_sha256":"$digest"}]}
REFERENCES
for profile in debug release; do
    "$native/pipelang-objectc" --project-root "$project" --project-entry Sequence.pipe \
        --entry ProductProof.Sequence.Multiply --host-symbol proof_ordered_product \
        --host-method Negative --host-method Upper --host-method Lower --host-method Exponent --host-method Bits --host-method Quotient32 \
        --source-libraries "$work/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target linux-x64 --llc "$llc" --profile "$profile" --output "$work/sequence-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -ffp-contract=off -frounding-math -fno-fast-math \
        -I"$sdk/include" "$project/TemporaryOrderedProduct.cpp" "$work/sequence-$profile.o" \
        "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/test-$profile"
    env -i /usr/bin/timeout 30 "$work/test-$profile"
done

/bin/bash "$(dirname "$0")/verify-controlled-product.sh" "$1" "$2" "$3/controlled" "$4" "$5" "$6"
