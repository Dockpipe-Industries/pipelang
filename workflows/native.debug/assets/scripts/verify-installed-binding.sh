#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

installed_sdk=$1
link_sdk=$2
llc=$3
cxx=$4
proof=$5
bin_directory=bin
if [[ -f "$installed_sdk/bin-directory" ]]; then
    bin_directory=$(<"$installed_sdk/bin-directory")
fi
cli="$installed_sdk/$bin_directory/pipelang"
assets=$(cd "$(dirname "$0")/../installed-binding" && pwd -P)

# The ELF machine field encodes EM_AARCH64 or EM_X86_64 in little-endian order.
case "$(uname -sm)" in
    "Linux x86_64")
        host_target=linux-x64
        other_target=linux-arm64
        other_machine='\267\000'
        ;;
    "Linux aarch64")
        host_target=linux-arm64
        other_target=linux-x64
        other_machine='\076\000'
        ;;
    *) exit 2 ;;
esac

mkdir -p "$proof/consumer/src" "$proof/provider"
cp "$assets/src/Entry.pipe" "$proof/consumer/src/"
source="$proof/consumer/src/Entry.pipe"
archive="$proof/provider/libfixture.a"
support_archive="$proof/provider/libfixture_support.a"
manifest="$proof/provider/native.json"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -I"$installed_sdk/include" \
    -c "$assets/Fixture.cpp" -o "$proof/fixture.o"
/usr/bin/ar rcs "$archive" "$proof/fixture.o"
build_support_archive() {
    "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror "-DFIXTURE_LOCAL_MARKER=$1" \
        -c "$assets/FixtureCopy.cpp" -o "$proof/fixture-copy.o"
    /usr/bin/ar rcs "$support_archive" "$proof/fixture-copy.o"
}

# A wrong local byte cannot invalidate the correct externally bound marker.
build_support_archive 2

digest() {
    sha256sum "$1" | cut -d ' ' -f 1
}

write_manifest() {
    local abi=$1 target=$2 operation=$3
    cat > "$manifest" <<MANIFEST
{
  "abi": "$abi",
  "target": "$target",
  "nonblocking_operations": ["fixture_async"],
  "archives": [{
    "path": "libfixture_support.a",
    "sha256": "$(digest "$support_archive")",
    "operations": []
  }, {
    "path": "libfixture.a",
    "sha256": "$(digest "$archive")",
    "operations": ["$operation", "fixture_async"]
  }]
}
MANIFEST
}

abi=pipelang.native-dependency.v1
write_manifest "$abi" "$host_target" fixture
cp "$archive" "$proof/reference.a"
cp "$manifest" "$proof/reference.json"
source_lib="$installed_sdk/share/pipelang-model/libraries/native"
source_lib_digest=$(digest "$source_lib/library.json")
references="$proof/libraries.json"
cat > "$references" <<REFERENCES
{
  "protocol": "pipelang.source-library-references.v1",
  "libraries": [{
    "root": "$source_lib",
    "descriptor": "library.json",
    "sha256": "$source_lib_digest"
  }]
}
REFERENCES
link_digest=$(<"$link_sdk/link-sdk.sha256")
native_digest=$(digest "$manifest")
base=(/usr/bin/env PATH=/no-compiler "$cli" build
    --project-root "$proof/consumer" --project-entry Entry.pipe --source-libraries "$references" --profile release --target "$host_target"
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
dependency=(--native-dependencies "$manifest" --native-dependencies-sha256 "$native_digest")
app="$proof/app"

"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.Run --output "$app"
output=$("$app")
test "$output" = 0
cp "$app" "$proof/last-good"
source "$(dirname "$0")/verify-provider-services.sh"
"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.CancelRun --output "$proof/cancel"
mkfifo "$proof/cancel-ready"
output=$("$proof/cancel" --cancel-body-on-readable-fd=9 9<> "$proof/cancel-ready")
test "$output" = 0
"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.CancelAfterSuccess --output "$proof/discard"
output=$("$proof/discard" --cancel-body-on-readable-fd=9 9<> "$proof/cancel-ready")
test "$output" = 0
"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.AsyncRun --output "$proof/async"
output=$("$proof/async" --require-two-suspensions)
test "$output" = 0

expect_rejection() {
    local name=$1 problem=$2
    shift 2
    if "${base[@]}" --entry BindingProof.Entry.Run --output "$app" "$@" > "$proof/$name.log" 2>&1; then
        printf 'Unexpectedly accepted %s\n' "$name" >&2
        exit 1
    fi
    cat "$proof/$name.log"
    grep -Fq "$problem" "$proof/$name.log"
    cmp "$app" "$proof/last-good"
}

expect_rejection missing-manifest 'missing installed native operation: fixture'

cp "$support_archive" "$proof/support-reference.a"
printf '\000' >> "$support_archive"
expect_rejection support-drift 'native dependency archive checksum mismatch: libfixture_support.a' "${dependency[@]}"
mv "$proof/support-reference.a" "$support_archive"

sed '/"path": "libfixture_support.a"/,+3d' "$proof/reference.json" > "$manifest"
expect_rejection missing-support 'undefined reference to' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
grep -Fq 'binding_fixture::copyPayload' "$proof/missing-support.log"
cp "$proof/reference.json" "$manifest"
jq '.archives[0].operations = ["fixture"] | .archives[1].operations = ["fixture_async"]' \
    "$proof/reference.json" > "$manifest"
expect_rejection wrong-provider 'missing native dependency export in libfixture_support.a: pipelang_dependency_v1_fixture' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"

cp "$support_archive" "$proof/support-reference.a"
/usr/bin/ar rcs "$support_archive" "$proof/fixture.o"
write_manifest "$abi" "$host_target" fixture
expect_rejection undeclared-provider 'undeclared native dependency export in libfixture_support.a:' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
mv "$proof/support-reference.a" "$support_archive"

cp "$proof/reference.json" "$manifest"
expect_rejection manifest-drift 'native dependency manifest checksum mismatch' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$link_digest"
write_manifest "$abi" "$host_target" other_operation
expect_rejection missing-import 'missing installed native operation: fixture' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
write_manifest pipelang.native-dependency.v2 "$host_target" fixture
expect_rejection bad-signature 'native dependency ABI signature mismatch' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
write_manifest "$abi" "$other_target" fixture
expect_rejection bad-target 'native dependency manifest target mismatch' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
cp "$proof/reference.json" "$manifest"
printf '\000' >> "$archive"
expect_rejection archive-drift 'native dependency archive checksum mismatch' "${dependency[@]}"

# Retain a valid archive index and change only the member machine identity.
cp "$proof/fixture.o" "$proof/wrong-target.o"
printf '%b' "$other_machine" | dd of="$proof/wrong-target.o" bs=1 seek=18 conv=notrunc status=none
rm "$archive"
/usr/bin/ar rcs "$archive" "$proof/wrong-target.o"
write_manifest "$abi" "$host_target" fixture
expect_rejection wrong-object "contains an object that does not match $host_target" \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"

# A same-name C function without its ABI signature is insufficient.
/usr/bin/objcopy --strip-symbol=pipelang_dependency_signature_v1_fixture "$proof/fixture.o" "$proof/no-signature.o"
rm "$archive"
/usr/bin/ar rcs "$archive" "$proof/no-signature.o"
write_manifest "$abi" "$host_target" fixture
expect_rejection missing-signature 'pipelang_dependency_signature_v1_fixture' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"

# A correct local byte cannot hide an invalid externally bound marker.
cp "$support_archive" "$proof/support-reference.a"
build_support_archive 1
bad_include="$proof/wrong-marker-include"
mkdir -p "$bad_include/pipelang/native"
sed 's/v1_##operation = 1/v1_##operation = 2/' "$installed_sdk/include/pipelang/native/dependency_v1.h" \
    > "$bad_include/pipelang/native/dependency_v1.h"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -I"$bad_include" \
    -c "$assets/Fixture.cpp" -o "$proof/wrong-marker.o"
rm "$archive"
/usr/bin/ar rcs "$archive" "$proof/wrong-marker.o"
write_manifest "$abi" "$host_target" fixture
expect_rejection wrong-marker 'invalid linked native dependency ABI marker: pipelang_dependency_signature_v1_fixture' \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")"
mv "$proof/support-reference.a" "$support_archive"

cp "$proof/reference.a" "$archive"
cp "$proof/reference.json" "$manifest"
cp "$source" "$proof/reference.pipe"
sed -i 's/Native.Call("fixture", NativePacket(42, binary)/Native.Call("fixture", 42/' "$source"
expect_rejection source-signature 'got int' "${dependency[@]}"
cat > "$source" <<'PIPE'
module BindingProof;
import PipeLang.Native;

public Class Entry {
    private static int Read(int remaining, CancellationToken token) {
        var slots = FixedArray<int,502>.Create(1);
        if (remaining == 0) {
            var available = Native.Call("fixture", NativePacket(0, ByteBuffer.Empty()), 0, token).IsSuccess;
            if (available)
                return slots.At(0);
            return 0;
        }
        return Read(remaining - 1, token) + slots.At(0);
    }

    public static int Run() {
        return Read(1, CancellationToken.None);
    }
}
PIPE
cp "$source" "$proof/recursive-dependency.pipe"
expect_rejection recursive-dependency 'native recursive call chain exceeds the stack storage limit' "${dependency[@]}"
sed -i 's/Native.Call("fixture", NativePacket(0, ByteBuffer.Empty()), 0, token).IsSuccess/token.IsCancellationRequested/' "$source"
"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.Run --output "$proof/recursive-control"

# The optimized call has no linked provider and needs no linked marker.
cat > "$source" <<'PIPE'
module BindingProof;
import PipeLang.Native;

public Class Entry {
    public static int Run() {
        if (false) {
            var unreachable = Native.Call("fixture", NativePacket(0, ByteBuffer.Empty()), 0, CancellationToken.None);
            if (!unreachable.IsSuccess)
                return 1;
        }
        return 0;
    }
}
PIPE
"${base[@]}" "${dependency[@]}" --entry BindingProof.Entry.Run --output "$proof/unreachable"
test "$("$proof/unreachable")" = 0
cp "$proof/reference.pipe" "$source"
# The call site's nonblocking claim must match the pinned manifest.
jq 'del(.nonblocking_operations)' "$proof/reference.json" > "$manifest"
if "${base[@]}" --entry BindingProof.Entry.AsyncRun --output "$proof/async-undeclared" \
    --native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")" > "$proof/effects.log" 2>&1; then
    echo 'Accepted an undeclared nonblocking native operation' >&2
    exit 1
fi
grep -Fq 'native operation is not declared nonblocking: fixture_async' "$proof/effects.log"
cp "$proof/reference.json" "$manifest"

sed 's/Native.CallNonblocking("fixture_async"/Native.Call("fixture_async"/' "$proof/reference.pipe" > "$source"
expect_rejection blocking-async 'blocking Native.Call is forbidden in async, lock and finally bodies' "${dependency[@]}"

for scope in lock finally; do
    {
        cat <<'PIPE'
module BindingProof;
import PipeLang.Native;
public Class Entry {
    private static int Blocking() {
        var reply = Native.Call("fixture", NativePacket(0, ByteBuffer.Empty()), 0, CancellationToken.None);
        if (!reply.IsSuccess)
            return 1;
        return 0;
    }
    public static int Run() {
PIPE
        if [[ "$scope" == lock ]]; then
            cat <<'PIPE'
        var gate = Lock.Create();
        lock (gate) {
            return Blocking();
        }
PIPE
        else
            cat <<'PIPE'
        try {
            return 0;
        } finally {
            int value = Blocking();
        }
PIPE
        fi
        printf '    }\n}\n'
    } > "$source"
    expect_rejection "blocking-$scope" 'blocking Native.Call is forbidden in async, lock and finally call closures' "${dependency[@]}"
done
cp "$proof/reference.pipe" "$source"
sha256sum "$cli" "$link_sdk/pipelang-objectc" \
    "$link_sdk/link-sdk.json" "$source_lib/library.json" "$manifest" "$archive" "$support_archive" "$source" > "$proof/inputs.sha256"
printf '%s\n' 'Installed native binding checks passed, including in-flight cancellation and cleanup.'
