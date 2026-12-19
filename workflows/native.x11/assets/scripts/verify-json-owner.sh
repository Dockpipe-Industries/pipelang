#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
llc=$4
archive=${5:-$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a}
project=$(cd "$(dirname "$0")/../json-owner" && pwd -P)
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)
mkdir -p "$work"
cat > "$work/references.json" <<REFERENCES
{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Json","sdk_manifest_sha256":"$digest"}]}
REFERENCES
for profile in debug release; do
    flags=(-O0 -g)
    if [[ $profile == release ]]; then
        flags=(-O2)
    fi
    "$sdk/share/pipelang-model/native-application/pipelang-objectc" \
        --project-root "$project" --project-entry ReaderOwner.pipe --entry JsonOwnerProof.ReaderOwner.Begin \
        --host-symbol proof_json_owner --host-method Finish --host-method Forget --host-method StoreInteger \
        --host-method LeakFailure --host-method LeakFault --host-method LeakCancelled --host-method ConstructorFault \
        --host-method OpenWriter --host-method FinishWriter --host-method Retire --host-method Stale \
        --host-method OrphanWriter --host-method FinishOrphan --host-method Hold --host-method Drop \
        --source-libraries "$work/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/owner-$profile.o"
    "$sdk/share/pipelang-model/native-application/pipelang-objectc" \
        --project-root "$project" --project-entry AsyncReaderOwner.pipe --entry JsonOwnerProof.AsyncReaderOwner.Hold \
        --host-symbol proof_async_json_owner --host-method Ping --host-multiple-tasks \
        --source-libraries "$work/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/async-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread "${flags[@]}" \
        -I"$sdk/include" "$project/TemporaryJsonOwner.cpp" "$work/owner-$profile.o" "$work/async-$profile.o" \
        "$archive" -ldl -o "$work/run-$profile"
    env -i /usr/bin/timeout 30 "$work/run-$profile"
    printf 'Hosted JSON source owner passed in %s\n' "$profile"
done

mkdir -p "$work/refusal/src"
cat > "$work/refusal/src/MutableService.pipe" <<'SOURCE'
module JsonOwnerRefusal;
import PipeLang.Json;
public Class MutableService {
    private JsonReader reader;
    public MutableService(JsonReader value) { reader = value; }
    public int Change() { reader = Json.CreateReader(); return 0; }
}
SOURCE
if "$sdk/share/pipelang-model/native-application/pipelang-objectc" \
    --project-root "$work/refusal" --project-entry MutableService.pipe --entry JsonOwnerRefusal.MutableService.Change \
    --host-symbol refused_mutable_service --source-libraries "$work/references.json" --sdk-prefix "$sdk" \
    --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" --target linux-x64 --profile release \
    --llc "$llc" --output "$work/refusal/owner.o" > "$work/refusal.log" 2>&1; then
    printf 'Mutable service identity was accepted\n' >&2
    exit 1
fi
grep -F 'object host service identity is fixed by its constructor' "$work/refusal.log"
test ! -e "$work/refusal/owner.o"

if [[ -n "${PIPELANG_JSON_OWNER_LEGACY_SDK:-}" ]]; then
    legacy=$PIPELANG_JSON_OWNER_LEGACY_SDK
    legacy_digest=${PIPELANG_JSON_OWNER_LEGACY_SHA256:?Pin the legacy SDK manifest}
    printf '%s  %s\n' "$legacy_digest" "$legacy/share/pipelang-model/sdk-manifest.json" | sha256sum --check --status
    cat > "$work/legacy-references.json" <<REFERENCES
{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Json","sdk_manifest_sha256":"$legacy_digest"}]}
REFERENCES
    "$legacy/share/pipelang-model/native-application/pipelang-objectc" \
        --project-root "$project" --project-entry ReaderOwner.pipe --entry JsonOwnerProof.ReaderOwner.Begin \
        --host-symbol proof_legacy_json_owner --host-method Finish \
        --source-libraries "$work/legacy-references.json" --sdk-prefix "$legacy" \
        --sdk-manifest "$legacy/share/pipelang-model/sdk-manifest.json" --sdk-manifest-sha256 "$legacy_digest" \
        --target linux-x64 --profile release --llc "$llc" --output "$work/legacy.o"
    "$cxx" -std=c++20 -O1 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread -I"$sdk/include" \
        "$project/TemporaryLegacyJsonOwner.cpp" "$work/legacy.o" "$archive" -ldl -o "$work/legacy-run"
    env -i /usr/bin/timeout 30 "$work/legacy-run"
fi
