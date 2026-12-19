#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
project=$(cd "$(dirname "$0")/../static-model" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)
mkdir -p "$work"
"$sdk/bin/pipelang-sdk-tool" model-bindings --sdk-prefix "$sdk" \
    --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
    --model-compiler "$sdk/bin/pipelang-modelc" --project-root "$project" --source-root src \
    --entry Operations.pipe --namespace static_model --output-directory "$work/model"
generate() {
    "$compiler" --project-root "$project" --source-root src --project-entry Operations.pipe \
        --entry "${3:-StaticModelProof.Operations}" --cpp-owner "$1" --output "$2"
}
for name in Value Echo Cancel Budget Fatal; do
    generate "$project/$name.json" "$work/$name.cpp"
done
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread \
        -frounding-math -fno-fast-math -ffp-contract=off -I"$sdk/include" -I"$project" -I"$work/model" \
        "$work/Value.cpp" "$work/Echo.cpp" "$work/Cancel.cpp" "$work/Budget.cpp" "$work/Fatal.cpp" \
        "$project/TemporaryStaticFunctionTest.cpp" -o "$work/test-$level"
    env -i /usr/bin/timeout 30 "$work/test-$level"
done
reject() {
    local filter=$1 diagnostic=$2 owner=${3:-StaticModelProof.Operations}
    jq "$filter" "$project/Value.json" > "$work/reject.json"
    if generate "$work/reject.json" "$work/reject.cpp" "$owner" > "$work/reject.log" 2>&1; then
        printf 'Unexpected static model function admission: %s\n' "$filter" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/reject.log"
    test ! -e "$work/reject.cpp"
}
reject '.onFailure = "fallback"' 'unsupported static model function failure policy'
reject '.noexcept = true' 'noexcept requires terminate policy'
reject '.evaluationSteps = 0' 'evaluationSteps must not exceed the default ceiling'
reject '.evaluationSteps = 65537' 'evaluationSteps must not exceed the default ceiling'
reject '.records["StaticModelProof.Input"].fields.increment = "start"' 'native fields overlap'
reject '.name = "Value();"' 'invalid C++ owner identifier'
reject '.' 'requires a fieldless nongeneric exported model' StaticModelProof.Stateful
reject '.source = "Escape" | .records = {}' 'values cannot escape objects, handles or dynamic storage' StaticModelProof.Unsafe
mkdir "$work/constructor"
cp "$project/src/"*.pipe "$work/constructor/"
sed -i '/public model Class Operations {/a\    public Operations() { int ignored = 1; }' "$work/constructor/Operations.pipe"
if "$compiler" --project-root "$work" --source-root constructor --project-entry Operations.pipe \
    --entry StaticModelProof.Operations --cpp-owner "$project/Value.json" --output "$work/constructor.cpp" \
    > "$work/constructor.log" 2>&1; then
    printf 'Unexpected authored static model constructor admission\n' >&2
    exit 1
fi
grep -F 'cannot bypass an authored constructor' "$work/constructor.log"
test ! -e "$work/constructor.cpp"
for macro in TEMPORARY_WRONG_STATIC_FIELD TEMPORARY_INSTANCE_STATIC_API TEMPORARY_LARGE_STATIC_FRAME; do
    if "$cxx" -std=c++20 -O0 -D"$macro"=1 -I"$sdk/include" -I"$project" -I"$work/model" \
        -c "$work/Value.cpp" -o "$work/rejected.o" > "$work/$macro.log" 2>&1; then
        printf 'Unexpected native ABI/frame admission: %s\n' "$macro" >&2
        exit 1
    fi
    grep -E 'static assertion failed|static model function exceeds 64 KiB' "$work/$macro.log"
    test ! -e "$work/rejected.o"
done
printf 'Static model function contract, ABI and resource refusals passed\n'
