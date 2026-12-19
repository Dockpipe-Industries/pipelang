#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=${1:?}
cxx=${2:?}
work=${3:?}
llc=${4:?}
assets=$(cd "$(dirname "$0")/../operation" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
runtime="$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a"
library="$sdk/share/pipelang-model/libraries/native"
mkdir -p "$work/app/src" "$work/nonblocking/src" "$work/async/src"
cp "$assets/HostedCounterSession.pipe" "$work/app/src/"
sed 's/Native.Call("counter_start"/Native.CallNonblocking("counter_start"/' \
    "$assets/HostedCounterSession.pipe" > "$work/nonblocking/src/HostedCounterSession.pipe"
sed '$d' "$assets/HostedCounterSession.pipe" > "$work/async/src/HostedCounterSession.pipe"
cat >> "$work/async/src/HostedCounterSession.pipe" <<'ASYNC'
    public async Task<Result<int,string>> Worker() {
        var result = await Native.CallAsync("counter_start", NativePacket(60, ByteBuffer.Empty()), 0,
            CancellationToken.None);
        if (result.IsFailure)
            return Result<int,string>.Failure("worker failed");
        return Result<int,string>.Success(0);
    }
}
ASYNC

checksum() {
    sha256sum "$1" | cut -d ' ' -f 1
}

/usr/bin/jq -n --arg root "$library" --arg digest "$(checksum "$library/library.json")" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{root: $root, descriptor: "library.json", sha256: $digest}]
}' > "$work/libraries.json"

"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -fPIE -pthread -I "$sdk/include" \
    -c "$assets/TemporaryHostedOperationTest.cpp" -o "$work/driver.o"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -fPIC -DCounterOpen=HostedCounterOpen -DCounterClose=HostedCounterClose \
    -c "$assets/TemporaryCounter.cpp" -o "$work/counter.o"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -fPIC -pthread \
    -c "$assets/TemporaryHostedCounterOwner.cpp" -o "$work/counter-owner.o"

hosted=(--source-root src --project-entry HostedCounterSession.pipe
    --entry NativeProof.HostedOperation.HostedCounterSession.Open
    --host-symbol proof_hosted_operations
    --host-method Probe --host-method Ticket --host-method Read --host-method RejectForeignRead
    --host-method RejectForeignClose --host-method Close --host-method OpenThenFail --host-method Closes
    --source-libraries "$work/libraries.json" --target linux-x64 --llc "$llc")

refuse() {
    local label=$1 diagnostic=$2 object=$3 project=$4
    shift 4
    if "$compiler" --project-root "$project" "${hosted[@]}" --profile "$profile" \
        "$@" --output "$object" > "$work/$label-$profile.log" 2>&1; then
        printf 'Hosted operation admission unexpectedly accepted %s (%s)\n' "$label" "$profile" >&2
        exit 1
    fi
    if ! grep -Ei "$diagnostic" "$work/$label-$profile.log"; then
        cat "$work/$label-$profile.log" >&2
        exit 1
    fi
}

module=libPipeLangCounter.so.1
mkdir -p "$work/complete" "$work/incomplete"
"$cxx" -shared "$work/counter.o" "$work/counter-owner.o" -pthread -o "$work/complete/$module"
# Missing an import on an untaken branch must prevent acquisition too.
"$cxx" -shared -fPIC -DCounterWait=AbsentWait "$assets/TemporaryCounter.cpp" -o "$work/incomplete/$module"

for invalid in "../$module" "libTest.so" "libTest.so.1/invalid"; do
    if "$compiler" --source "$assets/CounterStart.pipe" --entry NativeProof.Operation.CounterStart.Run \
        --target linux-x64 --profile debug --output "$work/refused-module.o" \
        --c-interop-cxx "$cxx" --c-interop-symbol hosted_checked_counter_start \
        --c-interop-operation counter_start --c-interop-module "$invalid" \
        --c-interop-include "$sdk/include" --c-interop-include "$assets" > "$work/refused-module.log" 2>&1; then
        printf 'Unexpectedly admitted a module path or an unversioned library\n' >&2
        exit 1
    fi
    grep -q 'versioned shared library soname' "$work/refused-module.log"
    test ! -e "$work/refused-module.o"
done

build_receiver() {
    local kind=$1
    local objects=()
    local module_flags=()
    if [[ $kind == optional ]]; then
        module_flags=(--c-interop-module "$module")
    else
        objects=("$work/counter.o" "$work/counter-owner.o")
    fi
    if [[ $kind == owner ]]; then
        module_flags+=(--c-interop-hosted-owner)
    fi
    for binding in CounterStart=counter_start CounterFrame=counter_frame CounterStop=counter_stop CloseCount=close_count; do
        entry=${binding%%=*}
        operation=${binding#*=}
        object="$work/${kind}-$entry-$profile.o"
        "$compiler" --source "$assets/$entry.pipe" --entry "NativeProof.Operation.$entry.Run" \
            --target linux-x64 --profile "$profile" --output "$object" \
            --c-interop-cxx "$cxx" --c-interop-symbol "hosted_checked_$operation" \
            --c-interop-operation "$operation" "${module_flags[@]}" --c-interop-include "$sdk/include" --c-interop-include "$assets"
        objects+=("$object")
    done
    archive="$work/${kind}-provider-$profile.a"
    /usr/bin/ar rcs "$archive" "${objects[@]}"
    manifest="$work/${kind}-native-$profile.json"
    /usr/bin/jq -n --arg archive "${archive##*/}" --arg digest "$(checksum "$archive")" '{
        abi: "pipelang.native-dependency.v1", target: "linux-x64",
        archives: [{path: $archive, sha256: $digest,
            operations: ["counter_start", "counter_frame", "counter_stop", "close_count"]}]
    }' > "$manifest"
    pin=$(checksum "$manifest")
    sealed=(--native-dependencies "$manifest" --native-dependencies-sha256 "$pin")
    "$compiler" --project-root "$work/app" "${hosted[@]}" --profile "$profile" \
        "${sealed[@]}" --linker /usr/bin/ld --output "$work/${kind}-$profile.o"
    # The host links one relocatable object plus the installed runtime. No
    # separate provider archive may accidentally supply an unsealed operation.
    "$cxx" -pie -pthread "$work/driver.o" "$work/${kind}-$profile.o" "$runtime" \
        -ldl -o "$work/${kind}-$profile"
}

for profile in debug release; do
    build_receiver optional
    env -i "$work/optional-$profile" 8589934592
    env -i LD_LIBRARY_PATH="$work/incomplete" "$work/optional-$profile" 8589934593
    env -i LD_LIBRARY_PATH="$work/complete" "$work/optional-$profile" module-only
    env -i LD_LIBRARY_PATH="$work/complete" "$work/optional-$profile"
    printf 'Checked optional module absence, missing symbol and owned release passed (%s).\n' "$profile"

    build_receiver owner
    env -i "$work/owner-$profile" worker
    printf 'Worker-owned hosted operations retained and retired resources (%s).\n' "$profile"

    build_receiver hosted
    env -i "$work/hosted-$profile"
    env -i "$work/hosted-$profile" worker 4294967297
    refuse exclusive 'hosted native operations require exclusive receiver access' \
        "$work/refused-exclusive-$profile.o" "$work/app" "${sealed[@]}" \
        --linker /usr/bin/ld --host-multiple-tasks
    test ! -e "$work/refused-exclusive-$profile.o"
    refuse linker 'hosted native dependencies require an absolute --linker' \
        "$work/refused-linker-$profile.o" "$work/app" "${sealed[@]}"
    test ! -e "$work/refused-linker-$profile.o"
    refuse nonblocking 'native operation is not declared nonblocking' \
        "$work/refused-nonblocking-$profile.o" "$work/nonblocking" "${sealed[@]}" --linker /usr/bin/ld
    test ! -e "$work/refused-nonblocking-$profile.o"
    refuse async 'hosted native operations require synchronous Native.Call' \
        "$work/refused-async-$profile.o" "$work/async" "${sealed[@]}" --linker /usr/bin/ld --host-method Worker
    test ! -e "$work/refused-async-$profile.o"

    refuse manifest-checksum 'native dependency manifest checksum mismatch' \
        "$work/refused-manifest-$profile.o" "$work/app" --linker /usr/bin/ld \
        --native-dependencies "$manifest" \
        --native-dependencies-sha256 0000000000000000000000000000000000000000000000000000000000000000
    test ! -e "$work/refused-manifest-$profile.o"
    cp "$archive" "$work/provider-saved-$profile.a"
    printf '\n' >> "$archive"
    refuse archive-checksum 'native dependency archive checksum mismatch' \
        "$work/refused-archive-$profile.o" "$work/app" "${sealed[@]}" --linker /usr/bin/ld
    test ! -e "$work/refused-archive-$profile.o"
    cp "$work/provider-saved-$profile.a" "$archive"

    # A manifest's extension is unrestricted, so this is a genuine .o output
    # alias rather than an earlier rejection of an invalid output suffix.
    manifest_alias="$work/native-alias-$profile.o"
    cp "$manifest" "$manifest_alias"
    original_manifest=$(checksum "$manifest_alias")
    refuse manifest-alias 'cannot overwrite the dependency manifest' "$manifest_alias" "$work/app" \
        --native-dependencies "$manifest_alias" --native-dependencies-sha256 "$original_manifest" \
        --linker /usr/bin/ld
    test "$(checksum "$manifest_alias")" = "$original_manifest"
    original_archive=$(checksum "$archive")
    archive_alias="$work/archive-alias-$profile.o"
    ln "$archive" "$archive_alias"
    refuse archive-alias 'cannot overwrite a dependency archive' "$archive_alias" "$work/app" \
        "${sealed[@]}" --linker /usr/bin/ld
    test "$(checksum "$archive")" = "$original_archive"
    test "$(checksum "$archive_alias")" = "$original_archive"
    printf 'Hosted sealed operations, receiver ownership and admission passed (%s).\n' "$profile"
done
