#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
sdk_digest=$2
link_sdk=$3
link_digest=$4
llc=$5
pnp=$6
proof=$7
assets=$(cd "$(dirname "$0")/.." && pwd -P)
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
revision=39f4e998ae32e4bb989349cb7e81e26ca0a9d45c
fixture_digest=71dd91feeeb7cbd53c6c4f90df1f20ec17cad032b43c50256b466d5b8c392a3c
fixture=docs/specs/fixtures/net-201-control.json

test "$(git -C "$pnp" rev-parse HEAD)" = "$revision"
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$sdk_digest"

mkdir "$proof" "$proof/src"
git -C "$pnp" show "$revision:$fixture" > "$proof/net-201-control.json"
printf '%s  %s\n' "$fixture_digest" "$proof/net-201-control.json" | sha256sum --check
for source in fixtures/ControlFixture fixtures/Fixture fixtures/FixtureFrame fixtures/FixtureSetup fixtures/FixtureVector CheckAssertions; do
    git -C "$pnp" show "$revision:workflows/check/assets/src/$source.pipe" > "$proof/src/${source##*/}.pipe"
done
cp "$assets/standalone-json/Net201.pipe" "$proof/src/Net201.pipe"

cat > "$proof/references.json" <<JSON
{
  "protocol": "pipelang.source-library-references.v1",
  "libraries": [
    {"sdk_library": "PipeLang.Json", "sdk_manifest_sha256": "$sdk_digest"},
    {"sdk_library": "PipeLang.Processes", "sdk_manifest_sha256": "$sdk_digest"},
    {"sdk_library": "PipeLang.Testing", "sdk_manifest_sha256": "$sdk_digest"}
  ]
}
JSON

"$sdk/bin/pipelang" build --project-root "$proof" --project-entry Net201.pipe \
    --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
    --sdk-manifest-sha256 "$sdk_digest" --target linux-x64 --profile release --entry Pnp.RepositoryChecks.Net201.Run \
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$proof/net201"

cd "$proof"
cp net-201-control.json exact-limit.json
remaining=$((65536 - $(wc -c < exact-limit.json)))
test "$remaining" -ge 0
printf '%*s' "$remaining" '' >> exact-limit.json
cp exact-limit.json over-limit.json
printf ' ' >> over-limit.json

monotonic_centiseconds() {
    local uptime rest
    read -r uptime rest < /proc/uptime
    local seconds=${uptime%.*} fractions=${uptime#*.}
    printf '%s\n' "$((10#$seconds * 100 + 10#$fractions))"
}

run_verifier() {
    local started ended result
    started=$(monotonic_centiseconds)
    result=$(timeout --kill-after=1s 5s ./net201 "$@")
    ended=$(monotonic_centiseconds)
    test "$result" = 0
    test "$((ended - started))" -lt 200
    printf 'NET-201 scenario %s passed in %s centiseconds\n' "$1" "$((ended - started))"
}

run_verifier 0
run_verifier 1 --cancel-body-on-readable-fd=3 3<<<cancel
run_verifier 2
run_verifier 3
run_verifier 4
status=0
timeout --kill-after=1s 0.05s /usr/bin/sleep 2 || status=$?
test "$status" -eq 124
printf 'Independent NET-201 watchdog rejected a controlled overrun\n'
sha256sum "$manifest" "$link_sdk/link-sdk.json" net-201-control.json net201 > inputs.sha256
