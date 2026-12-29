#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh
sdk=$1
proof=$2
pin=$3
suffix=$4
shift 4

consumer="$proof/comparison-consumer"
library="$consumer/source library"
descriptor="$proof/provider/comparison.json"
mkdir -p "$consumer/src"
cp -R modules/crypto-stream/comparison "$library"
cp tests/crypto-comparison/Entry.pipe "$consumer/src/"
root="$library"
if [[ $suffix == .exe ]]; then
    root=$(cygpath -m "$root")
fi
digest() {
    sha256sum - < "$1" | cut -d' ' -f1
}

jq -n --arg sdk "$pin" --arg root "$root" --arg descriptor "$(digest "$library/library.json")" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [
        {sdk_library: "PipeLang.Native", sdk_manifest_sha256: $sdk},
        {root: $root, descriptor: "library.json", sha256: $descriptor}
    ]
}' > "$consumer/references.json"
for entry in Run Cancel; do
    services=native,host
    if [[ $entry == Cancel ]]; then
        services+=,synchronization
    fi
    "$sdk/bin/pipelang$suffix" build --project-root "$consumer" --project-entry Entry.pipe \
        --target-capabilities "$services" \
        --source-libraries "$consumer/references.json" --entry "ComparisonProof.Entry.$entry" \
        --sdk-prefix "$sdk" --sdk-manifest "$sdk/share/pipelang-model/sdk-manifest.json" \
        --sdk-manifest-sha256 "$pin" --native-dependencies "$descriptor" \
        --native-dependencies-sha256 "$(digest "$descriptor")" --output "$consumer/$entry$suffix" "$@"
done
for entry in Run Cancel; do
    command=("$consumer/$entry$suffix")
    if [[ $entry == Cancel ]]; then
        command+=(--cancel-body-after-ms=100)
    fi
    "${command[@]}" > "$consumer/$entry.output"
    [[ $(tr -d '\r' < "$consumer/$entry.output") == 0 ]]
done
sha256sum "$descriptor" "$library/library.json" "$consumer/Run$suffix" "$consumer/Cancel$suffix"
