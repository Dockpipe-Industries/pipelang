#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Rehearsal only. Use fresh local identities and never contact a hosted registry.
set -euo pipefail
umask 077

source_root=$PWD/examples/pipeview-settings
shared=$PWD/examples/pipeview-button/serve/src
host=$PIPESERVE/share/pipeserve/host
cli=$SDK/bin/pipelang
manifest=$SDK/share/pipelang-model/sdk-manifest.json
test "$(sha256sum "$manifest" | cut -d' ' -f1)" = "$SDK_SHA"
test "$(sha256sum "$LINK/link-sdk.json" | cut -d' ' -f1)" = "$LINK_SHA"
test "$(sha256sum "$TLS" | cut -d' ' -f1)" = "$TLS_SHA"
mkdir "$OUT"
cd "$OUT"
out=$PWD
project=$out/project
package=$out/host
admin=$out/admin
mkdir "$package" "$project" "$project/src"
cp -R "$host/src" "$package/src"
printf '%s\n' 'PipeServe.Host for the local settings example.' > "$package/README.md"
jq -n --arg sdk "$SDK_SHA" '{
    protocol: "pipelang.packages.v1", registry: "local", sdk_sha256: $sdk,
    dependencies: [], publishers: [],
    package: {
        name: "PipeServe.Host", version: "0.1.0",
        description: "HTTPS transport for the settings example.",
        authors: ["PipeServe contributors"], license: "Apache-2.0",
        repository: "https://github.com/Dockpipe-Industries/pipeserve",
        homepage: "https://github.com/Dockpipe-Industries/pipeserve",
        keywords: ["host"], readme: "README.md"
    }
}' > "$package/pipelang.json"

"$cli" package pack --publisher rehearsal --project-root "$package"
jq -S '.sources | sort_by(.path)' "$host/library.json" > installed.json
jq -S '.sources | sort_by(.path)' "$package/library.json" > packed.json
cmp installed.json packed.json

# These keys belong only to the disposable test identities.
cleanup_keys() {
    rm -f "$out/publisher.key" "$admin/signing.key"
}
trap cleanup_keys EXIT
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out publisher.key
openssl pkey -in publisher.key -pubout -out publisher.pem
"$cli" package sign --project-root "$package" --publisher rehearsal --key "$out/publisher.key"
"$cli" package init-registry --registry local --admin "$admin"
"$cli" package authorize --registry local --admin "$admin" --name PipeServe.Host \
    --publisher rehearsal --public-key "$out/publisher.pem"
"$cli" package publish --registry local --admin "$admin" --project-root "$package" \
    --identity PipeServe.Host@0.1.0 --primary "$out/registry" --mirror "$out/mirror"

# Re-resolve in a scratch project and compare before building from the reviewed lock.
cp "$admin/local.pem" "$admin/local.floor" "$project/"
jq --arg sdk "$SDK_SHA" '.sdk_sha256 = $sdk' "$source_root/serve/pipelang.json" > "$project/pipelang.json"
index=$(cat registry/current)
printf 'invalid signature\n' > "mirror/indexes/$index.sig"
if "$cli" package update --project-root "$project" --origin "$out/mirror" > rejected.log 2>&1; then
    echo "An invalid index signature was accepted" >&2
    exit 1
fi
grep -q "package.tool_failed openssl" rejected.log
echo "Rejected invalid index signature"
test ! -e "$project/pipelang.lock.json"
"$cli" package update --project-root "$project" --origin "$out/registry"
if ! cmp "$source_root/serve/pipelang.lock.json" "$project/pipelang.lock.json"; then
    echo "Review the generated project manifest and lock before changing the example pins" >&2
    exit 1
fi
cp "$source_root"/serve/pipelang{,.lock}.json "$project/"
"$cli" package install --project-root "$project" --cache "$out/cache" --origin "$out/registry"
cat "$project/.pipelang/install.receipt"
grep -Eq "^downloads=[1-9][0-9]*$" "$project/.pipelang/install.receipt"

cp "$source_root"/serve/src/*.pipe "$source_root/Settings.pipe" "$project/src/"
for unit in ButtonApplication ButtonServer ButtonSessions SessionClock SaveForms SessionSnapshot; do
    cp "$shared/$unit.pipe" "$project/src/"
done

"$SDK/bin/pipelang-sdk-tool" bindings --view-backend html \
    --sdk-prefix "$SDK" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$SDK_SHA" \
    --model-compiler "$SDK/bin/pipelang-modelc" --view-compiler "$SDK/bin/pipelang-model-viewc" \
    --namespace button_example --model "$project/src/Settings.pipe" --view "$source_root/Settings.pview" \
    --output-directory "$out/bindings"
cp "$out/bindings/ModelView.pipe" "$project/src/"
"$cli" build --project-root "$project" --project-entry ButtonServer.pipe \
    --offline --cache "$out/cache" --sdk-prefix "$SDK" \
    --sdk-manifest "$manifest" --sdk-manifest-sha256 "$SDK_SHA" \
    --link-sdk "$LINK" --link-sdk-sha256 "$LINK_SHA" --target linux-x64 --profile release \
    --llc "$LLC" --linker /usr/bin/ld --native-dependencies "$TLS" --native-dependencies-sha256 "$TLS_SHA" \
    --entry ButtonDemo.ButtonServer.Run --output "$out/button-serve"
cat "$project/.pipelang/install.receipt"
grep -qx 'downloads=0' "$project/.pipelang/install.receipt"
cmp "$source_root/serve/pipelang.lock.json" "$project/pipelang.lock.json"
