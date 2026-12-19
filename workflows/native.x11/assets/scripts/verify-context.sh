#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
llc=$4
project=$(cd "$(dirname "$0")/../fault-context" && pwd -P)
runtime="$sdk/share/pipelang-model/native-application"
mkdir -p "$work"

compile_context() {
    "$runtime/pipelang-objectc" --project-root "$1" --project-entry Transfer.pipe \
        --entry FaultProof.Transfer.Run --host-method Expected --host-method Cancel \
        --host-symbol transfer_proof --target linux-x64 --profile "$2" --llc "$llc" --output "$3"
}

for profile in debug release; do
    compile_context "$project" "$profile" "$work/context-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread -UNDEBUG -I"$sdk/include" \
        "$project/TemporaryContextTest.cpp" "$work/context-$profile.o" \
        "$runtime/libpipelang_native_app_runtime.a" -ldl -o "$work/context-$profile"
    env -i /usr/bin/timeout 10 "$work/context-$profile"
done

verify_rejection() {
    local case_name=$1
    local diagnostic=$2
    local candidate="$work/$case_name"
    shift 2
    mkdir "$candidate"
    cp -R "$project/src" "$candidate/"
    sed -i "$1" "$candidate/src/Transfer.pipe"
    sed -i "$2" "$candidate/src/TransferFault.pipe"
    if compile_context "$candidate" debug "$candidate/invalid.o" > "$candidate/invalid.log" 2>&1; then
        printf 'Unexpected fault record acceptance for %s\n' "$case_name" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$candidate/invalid.log"
    test ! -e "$candidate/invalid.o"
}

shape='a fault record with an Error and one to four int fields'
binding='requires the current catch binding'
verify_rejection replacement "$binding" \
    's/TransferFault(primary,/TransferFault(Error("replacement"),/' ''
verify_rejection nested "$binding" \
    's/throw;/throw TransferFault(primary, 1, 2);/' ''
verify_rejection wrong-type "$shape" \
    's/4294967297/true/' 's/int Release/bool Release/'
verify_rejection empty "$shape" \
    's/primary, -7, 4294967297/primary/' '/public int/d'
verify_rejection excessive "$shape" \
    's/4294967297/1, 2, 3, 4/' '/public int Release;/a\    public int Third;\n    public int Fourth;\n    public int Fifth;'
verify_rejection asynchronous 'require synchronous recovery' \
    's/public Result<int,string> Run/public async Task<Result<int,string>> Run/' ''

digest=$(sha256sum "$sdk/share/pipelang-model/sdk-manifest.json" | cut -d ' ' -f 1)
"$sdk/bin/pipelang-sdk-tool" model-bindings --sdk-prefix "$sdk" \
    --sdk-manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sdk-manifest-sha256 "$digest" \
    --model-compiler "$sdk/bin/pipelang-modelc" --project-root "$project" --source-root src \
    --entry Transfer.pipe --namespace generated_transfer --output-directory "$work/bindings"
for level in 0 2; do
    "$cxx" -std=c++20 -O"$level" -Wall -Wextra -Werror -pthread -UNDEBUG \
        -I"$work/bindings" -I"$sdk/include" "$project/TemporaryContextModelTest.cpp" \
        -o "$work/context-model-$level"
    env -i /usr/bin/timeout 10 "$work/context-model-$level"
done
printf '%s\n' 'Generated model preserved original exception and independent cleanup details.'
