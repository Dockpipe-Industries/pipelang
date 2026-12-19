#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

shared=$1
profile=$2
shift 2
runtime=libpipelang_native_app_runtime.so.19
bundle="$shared/$profile"
mkdir "$bundle"
app="$bundle/consumer"
application=("$@" --linux-shared-runtime --entry OperationProof.StatusProof.Run --output "$app")

build_with_sdk() {
    local sdk=$1
    "${application[@]}" --link-sdk "$sdk" --link-sdk-sha256 "$(<"$sdk/link-sdk.sha256")"
}

if build_with_sdk "$shared/plain" > "$bundle/plain.log" 2>&1; then
    echo 'Provider accepted without the pinned support libraries' >&2
    exit 1
fi
grep -F 'link SDK staged with --native-dependencies' "$bundle/plain.log"
test ! -e "$app"
test ! -e "$bundle/$runtime"

build_with_sdk "$shared/sdk"
cmp "$shared/sdk/$runtime" "$bundle/$runtime"
mkdir "$bundle/relocated"
cp "$app" "$bundle/$runtime" "$bundle/relocated/"
observed=$(env -i "$bundle/relocated/consumer")
test "$observed" = 0
readelf -Wd "$app" > "$bundle/dynamic.txt"
grep -F "Shared library: [$runtime]" "$bundle/dynamic.txt"
grep -F 'Library runpath: [$ORIGIN]' "$bundle/dynamic.txt"
if grep -F "$shared" "$bundle/dynamic.txt"; then
    echo 'Native dependencies leaked an absolute SDK path' >&2
    exit 1
fi

# Modify only this proof's private archive, then restore it before the next profile.
archive="$shared/../operations.a"
cp "$archive" "$bundle/original.a"
printf 'drift' >> "$archive"
if build_with_sdk "$shared/sdk" > "$bundle/drift.log" 2>&1; then
    echo 'Changed archive replaced the last good executable' >&2
    exit 1
fi
mv "$bundle/original.a" "$archive"
grep -F 'native dependency archive checksum mismatch' "$bundle/drift.log"
cmp "$app" "$bundle/relocated/consumer"
cmp "$bundle/$runtime" "$bundle/relocated/$runtime"
printf 'Shared runtime provider relocation and refusal controls passed in %s\n' "$profile"
