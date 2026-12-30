#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run on Linux x64 with the IA32 compatibility layer enabled.
set -euo pipefail
export LC_ALL=C
sdk=${1:?Supply an installed Linux x64 SDK}
host_pin=${2:?Supply the approved host manifest digest}
x64=${3:?Supply the Linux x64 link SDK}
x64_pin=${4:?Supply the approved x64 link digest}
i686=${5:?Supply the i686 SSE2 link SDK}
i686_pin=${6:?Supply the approved i686 link digest}
proof=${7:?Supply a fresh absolute proof path}
[[ "$proof" == /* && $# == 7 ]]
mkdir "$proof"
assets=$(cd "$(dirname "$0")/.." && pwd -P)
source="$assets/OwnedReferences.pipe"
model="$sdk/share/pipelang-model"
compiler="$model/native-application/pipelang-objectc"
tool="$sdk/bin/pipelang-sdk-tool"
llc=$(command -v llc)
linker=$(command -v ld.lld)
"$tool" verify --prefix "$sdk" --manifest "$model/sdk-manifest.json" --sha256 "$host_pin"
sha256sum "$source" "$compiler" "$llc" "$linker" "$model/sdk-manifest.json" > "$proof/inputs.sha256"

verify_target() {
    local target=$1 link=$2 digest=$3
    local description profile program scenario status
    "$tool" verify --prefix "$link" --manifest "$link/link-sdk.json" --sha256 "$digest"
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --describe-target --target "$target" --target-capabilities none --link-sdk-sha256 "$digest" > target.json
    description=$(sha256sum < target.json | cut -d' ' -f1)
    sha256sum target.json "$link/link-sdk.json" > identities.sha256
    for profile in debug release; do
        program="$PWD/$profile"
        "$compiler" --source "$source" --entry NativeProof.References.App.Run \
            --target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$description" \
            --link-sdk "$link" --link-sdk-sha256 "$digest" --llc "$llc" --linker "$linker" \
            --executable --profile "$profile" --output "$program"
        sha256sum "$program" >> identities.sha256
        for scenario in {0..7}; do
            status=0
            timeout 8 env -i "$program" "$scenario" > "$profile.$scenario.stdout" 2> "$profile.$scenario.stderr" || status=$?
            printf '%s\n' "$status" > "$profile.$scenario.status"
            if (( status != 0 )) || [[ -s "$profile.$scenario.stderr" ]] ||
                ! printf '17\n' | cmp -s - "$profile.$scenario.stdout"; then
                echo "Owned reference mismatch for $target/$profile scenario $scenario" >&2
                exit 1
            fi
        done
    done
    sha256sum --check --status identities.sha256
    echo "Verified 16 reference cases for $target"
}

verify_target linux-x64 "$x64" "$x64_pin"
verify_target linux-i686-sse2-hosted "$i686" "$i686_pin"
sha256sum --check --status "$proof/inputs.sha256"
