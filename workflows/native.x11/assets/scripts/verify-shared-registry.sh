#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
work=$2
link_sdk=$3
link_digest=$4
llc=$5
cxx=${6:?Select the verified C++ compiler for hosted checks}
source_file="$(dirname "$0")/../operation/SharedRegistry.pipe"
mkdir -p "$work/src"
policy="$(dirname "$source_file")/WorkerPolicy.pipe"
cp "$source_file" "$policy" "$work/src/"
build=("$sdk/bin/pipelang" build --project-root "$work" --project-entry SharedRegistry.pipe
    --target linux-x64 --entry OperationProof.SharedRegistry.Run --llc "$llc" --linker /usr/bin/ld
    --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")

for profile in debug release; do
    "${build[@]}" --profile "$profile" --output "$work/registry-$profile"
    observed=$(env -i "$work/registry-$profile")
    test "$observed" = 0
    printf 'Shared field identity, isolation and parallel updates passed in %s\n' "$profile"
done

assets=$(cd "$(dirname "$source_file")" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
runtime="$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -fPIE -pthread -I "$sdk/include" \
    -c "$assets/TemporaryHostedSharedRegistryTest.cpp" -o "$work/hosted-registry-driver.o"
for profile in debug release; do
    "$compiler" --source "$assets/HostedSharedRegistry.pipe" \
        --entry NativeProof.HostedSharedRegistry.Registry.Shared --host-symbol proof_hosted_shared_registry \
        --host-constructor '(int)' --host-method Constructors --host-method Local --host-method Separate \
        --host-method StoreSeparate --host-method Advance --target linux-x64 --profile "$profile" \
        --llc "$llc" --output "$work/hosted-registry-$profile.o"
    "$cxx" -pie -pthread "$work/hosted-registry-driver.o" "$work/hosted-registry-$profile.o" "$runtime" \
        -o "$work/hosted-registry-$profile"
    env -i /usr/bin/timeout 15 "$work/hosted-registry-$profile"
    printf 'Hosted shared field identity across bindings, final destruction and rebind passed in %s\n' "$profile"
done

refuse_shared() {
    local label=$1 rewrite=$2 message=$3
    sed "$rewrite" "$source_file" > "$work/src/SharedRegistry.pipe"
    if "${build[@]}" --profile release --output "$work/$label" > "$work/$label.log" 2>&1; then
        printf 'Unexpected shared synchronization acceptance for %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$message" "$work/$label.log"
    test ! -e "$work/$label"
}

refuse_shared local 's/Lock firstGate = gate;/Lock firstGate = Lock.Shared();/' 'private synchronization field initializer'
refuse_shared rebind 's/public SharedRegistry() {}/public SharedRegistry() { gate = Lock.Create(); }/' 'cannot be rebound'
refuse_shared explicit 's/public SharedRegistry() {}/public SharedRegistry() { this.values = ConcurrentDictionary<int,int>.Empty(); }/' 'cannot be rebound'
refuse_shared sequence 's/ConcurrentDictionary<int,int> separate = ConcurrentDictionary<int,int>.Shared()/ConcurrentQueue<int> separate = ConcurrentQueue<int>.Shared()/' 'unknown concurrent collection constructor'

sed 's/public static pure Result/public static Result/' "$policy" > "$work/src/WorkerPolicy.pipe"
refuse_shared effect-worker '' 'parallel static helper requires'
sed 's/Increment(int value)/Increment(int value, Lock gate)/;s/Increment(value)/Increment(value, Lock.Create())/' \
    "$policy" > "$work/src/WorkerPolicy.pipe"
refuse_shared construct-lock '' 'pure methods cannot construct synchronization state'
sed 's/Advance(int value)/Advance(int value, Lock borrowed)/' "$policy" > "$work/src/WorkerPolicy.pipe"
refuse_shared borrowed-lock '
    s/Advance(0)/Advance(0, Lock.Create())/
    s/Advance(-1)/Advance(-1, secondGate)/
    s/Advance(firstTable.At(1))/Advance(firstTable.At(1), firstGate)/
    s/Advance(secondTable.At(1))/Advance(secondTable.At(1), secondGate)/
' \
    'parallel object helper requires deeply owned value arguments'
