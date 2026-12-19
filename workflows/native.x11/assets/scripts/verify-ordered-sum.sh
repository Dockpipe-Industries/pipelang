#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$6
project=$(cd "$(dirname "$0")/../ordered-sum" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)
mkdir -p "$work"
cat > "$work/references.json" <<REFERENCES
{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Numerics","sdk_manifest_sha256":"$digest"}]}
REFERENCES

for profile in debug release; do
    "$native/pipelang-objectc" --project-root "$project" --project-entry Sequence.pipe \
        --entry NumericsProof.Sequence.Add --host-symbol proof_ordered_sum \
        --host-method Exponent --host-method SignedUpper --host-method Lower \
        --source-libraries "$work/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target linux-x64 --llc "$llc" --profile "$profile" --output "$work/sequence-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -ffp-contract=off \
        -I"$sdk/include" "$project/TemporaryOrderedSum.cpp" "$work/sequence-$profile.o" \
        "$native/libpipelang_native_app_runtime.a" -ldl -o "$work/test-$profile"
    env -i /usr/bin/timeout 30 "$work/test-$profile"
done

/bin/bash "$(dirname "$0")/verify-ordered-product.sh" "$1" "$2" "$3/product" "$4" "$5" "$6"
