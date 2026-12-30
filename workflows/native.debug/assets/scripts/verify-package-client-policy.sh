#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run in the offline Linux x64 installer container with the matching SDK.
set -euo pipefail
repo=${1:?Supply the dev source export}
sdk=${2:?Supply the installed SDK}
pin=${3:?Supply the reviewed SDK digest}
compiler=${4:?Supply the native C++ compiler}
proof=${5:?Supply a new absolute result directory}
mkdir "$proof"
cd "$proof"
export TMPDIR="$proof"
runtime=share/pipelang-model/native-application
manifest=share/pipelang-model/sdk-manifest.json
prefix="$proof/Installed SDK"
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$1" --manifest "$1/$manifest" --sha256 "$pin"
}
verify "$sdk"
cp -a "$sdk" "$prefix"
mkdir -p source/tooling/packages
ln -s "$repo/workflows" source/workflows
cp -r "$repo/tooling/packages/"{platform.json,libraries.json,client} source/tooling/packages/
policy=tooling/packages/client-capabilities.txt
install_client() {
    bash "$repo/workflows/build/assets/scripts/install-package-client.sh" \
        "$proof/source" "$prefix" "$compiler" "$sdk/$runtime/libpipelang_platform.a"
}
for capability in host process network filesystem native; do
    tr ',' '\n' < "$repo/$policy" | grep -Fxv "$capability" | paste -sd, > "source/$policy"
    if install_client > "$capability.log" 2>&1; then
        echo "Unexpected installation without $capability" >&2
        exit 1
    fi
    grep -F "target linux-x64 lacks capability $capability required by PackageTool." "$capability.log"
    verify "$prefix"
done
grep -Fq 'PackageTool.Https.Fetch via curl' network.log
cp "$repo/$policy" "source/$policy"
install_client
verify "$prefix"

# Exercise the shared Windows and macOS description helper on Linux.
# Synthetic link identities prove only selection and rejection behavior.
cat > describe.cmake <<'CMAKE'
include("${repo}/sdk/pipeview/model/cmake/StageApplicationTools.cmake")
describe_package_client("${object}" "${policy}" "${output}"
    --target "${target}" --link-sdk-sha256 "${digest}" ${platform})
CMAKE
digest=$(printf fixture | sha256sum | cut -d' ' -f1)
describe() {
    cmake -Drepo="$repo" -Dobject="$sdk/$runtime/pipelang-objectc" -Dpolicy="$proof/source/$policy" \
        -Doutput="$proof/$target.json" -Dtarget="$target" -Ddigest="$digest" -Dplatform="$platform" -P describe.cmake
}
for target in linux-x64 linux-arm64 windows-x64 windows-arm64 macos-x64 macos-arm64; do
    platform=
    if [[ $target == macos-* ]]; then
        platform='--macos-sdk-version;13.0'
    fi
    sed 's/$/\r/' "$repo/$policy" > "source/$policy"
    describe
    jq -e --arg target "$target" '.id == $target and (.runtime.allowed_capabilities | index("network") != null)' \
        "$target.json" > /dev/null
    cp "$target.json" "$target.original"
    for denied in none filesystem,host,native,process,synchronization; do
        printf '%s\n' "$denied" > "source/$policy"
        if describe > "$target-$denied.log" 2>&1; then
            echo "Unexpected network admission for $target" >&2
            exit 1
        fi
        grep -Fq "target $target lacks capability network" "$target-$denied.log"
        cmp "$target.json" "$target.original"
    done
    echo "$target passed the package client description controls"
done
verify "$sdk"
