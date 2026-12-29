#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
repo=$1
sdk=$2
root=$3
compiler=$4
digest=$5
llc=${6:-/usr/bin/llc}
[[ "$llc" == /* && -x "$llc" ]]
case "$(uname -m)" in
    x86_64) target=linux-x64 ;;
    aarch64) target=linux-arm64 ;;
    riscv64) target=linux-rv64gc-hosted ;;
    *) echo 'Unsupported Linux package client architecture' >&2; exit 1 ;;
esac
model="$sdk/share/pipelang-model"
runtime="$model/native-application"
test -x "$runtime/pipelang-packages"
mkdir -p "$root/project/src" "$root/home"
printf '%s\n' "$compiler" > "$root/compiler"
bash "$repo/workflows/native.debug/assets/scripts/stage-runtime-sdk.sh" \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" \
    "$root/link" "$root/compiler" "$sdk/bin/pipelang-sdk-tool"

# Build the disposable registry fixture using the same SDK as the consumer.
jq --arg digest "$digest" '.libraries += [{sdk_library: "PipeLang.Packages"}] | .libraries[].sdk_manifest_sha256 = $digest' \
    "$repo/tooling/packages/libraries.json" > "$root/libraries.json"
native=(--llc "$llc" --linker /usr/bin/ld --link-sdk "$root/link"
    --link-sdk-sha256 "$(cat "$root/link/link-sdk.sha256")" --target "$target" --profile release)
operator_options=()
if [[ $target == linux-rv64gc-hosted ]]; then
    operator_options=(--target-capabilities filesystem,host,process)
fi
"$sdk/bin/pipelang" build --project-root "$repo/tooling/packages" --project-entry Entry.pipe --resource-budget "$repo/tooling/packages/compiler-budget.json" \
    --entry Packages.App.Run --source-libraries "$root/libraries.json" \
    --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" --sdk-manifest-sha256 "$digest" \
    "${native[@]}" "${operator_options[@]}" --output "$root/operator"
# RV64 starts with no implicit services. The application and local restore
# probes additionally reach provider, network and synchronization operations.
if [[ $target == linux-rv64gc-hosted ]]; then
    native+=(--target-capabilities filesystem,host,native,network,process,synchronization)
fi
"$root/operator" rehearse "$root/registry" "$root/operator" "$model/sdk-manifest.json"
"$root/operator" test-consumer "$root/operator" "$root/registry" "$sdk" "$root/link" \
    "$llc" "$repo/workflows/packages/assets/consumer/Consumer.pipe" "$target"

cd "$root/project"
cp "$repo/workflows/packages/assets/consumer/Consumer.pipe" src/
cp "$root/registry/project/local.pem" .
printf '0' > local.floor
export HOME="$root/home" PATH="$sdk/bin:/usr/bin:/bin"
unset DOCKPIPE_BIN XDG_CACHE_HOME
origin="$root/registry/primary"

reject() {
    if "$@" > "$root/rejected.log" 2>&1; then
        echo "Expected rejection of $*" >&2
        exit 1
    fi
}

pipelang package add Example@1.0.0 --publisher team --registry local --origin "$origin"
jq -e --arg digest "$digest" '.protocol == "pipelang.packages.v1" and .registry == "local"
    and .sdk_sha256 == $digest and .dependencies == ["Example@1.0.0"]' pipelang.json
jq -e '.protocol == "pipelang.packages.lock.v1" and .packages[0].name == "Example"
    and .packages[0].version == "1.0.0" and .packages[0].publisher == "team"
    and (.packages[0].sources[0].sha256 | test("^[0-9a-f]{64}$"))' pipelang.lock.json
cp pipelang.lock.json "$root/reviewed"
cp pipelang.json "$root/manifest"
pipelang package update --origin "$origin"
reject pipelang package add Example@2.0.0 --publisher team --origin "$origin"
reject pipelang package add Example@1.0.0 --publisher other --origin "$origin"
cmp "$root/manifest" pipelang.json
cmp "$root/reviewed" pipelang.lock.json
reject pipelang package install --offline
grep -Fq package.offline_miss "$root/rejected.log"

build=(pipelang build --project-root "$PWD" --project-entry Consumer.pipe --entry Consumer.Program.Run "${native[@]}")
"${build[@]}" --origin "$origin" --output "$root/cold"
"$root/cold"
grep -Fxq downloads=1 .pipelang/install.receipt
ln -s "$HOME/.cache/pipelang/packages" "$root/cache-link"
reject pipelang package install --offline --cache "$root/cache-link/"
grep -Fq 'expected a package directory' "$root/rejected.log"
reject flock "$HOME/.cache/pipelang/packages" pipelang package install --offline
grep -Fq 'package directory is busy' "$root/rejected.log"
pipelang package install --offline
"${build[@]}" --offline --output "$root/warm"
"$root/warm"
grep -Fxq downloads=0 .pipelang/install.receipt
cmp "$root/reviewed" pipelang.lock.json

bash "$repo/workflows/release/assets/scripts/test-installed-application.sh" \
    "$repo" "$root" "$sdk" "$digest" "${native[@]}"

# Pin a different source SDK to this exact graph for an install-only consumer.
source_digest=$(printf '%s' test-source-sdk | sha256sum | cut -d' ' -f1)
jq --arg source "$source_digest" '.sdk_sha256 = $source | .sdk_imports = {libraries: ["PipeLang.Json"]}' \
    "$root/manifest" > pipelang.json
jq --arg source "$source_digest" '.sdk_sha256 = $source' "$root/reviewed" > pipelang.lock.json
reject pipelang package install --offline
grep -Fq package.registry_or_sdk_mismatch "$root/rejected.log"

jq -n --arg host "$digest" --arg source "$source_digest" \
    --arg project "$(sha256sum pipelang.json | cut -d' ' -f1)" \
    --arg lock "$(sha256sum pipelang.lock.json | cut -d' ' -f1)" \
    '{protocol:"pipelang.packages.host.v1", host_sdk_sha256:$host,
      source_sdk_sha256:$source, project_sha256:$project, lock_sha256:$lock}' > "$root/host"
pipelang package bind-host
diff -u <(jq -S . "$root/host") <(jq -S . pipelang.host.json)
pipelang package install --offline

# Only the compiler import follows the installed SDK. Both inputs retain the publisher identity.
jq -e --arg host "$digest" '
    [.libraries[] | select(.sdk_library == "PipeLang.Json")] ==
    [{sdk_library: "PipeLang.Json", sdk_manifest_sha256: $host}]
' .pipelang/references.json
jq -se --arg source "$source_digest" 'length == 2 and all(.[]; .sdk_sha256 == $source)' \
    pipelang.json pipelang.lock.json

reject pipelang package update --origin "$origin"
for field in host_sdk_sha256 source_sdk_sha256 project_sha256 lock_sha256; do
    jq --arg field "$field" '.[$field] = ("0" * 64)' "$root/host" > pipelang.host.json
    reject pipelang package install --offline
    grep -Eq 'package.(registry_or_sdk_mismatch|host_sdk_mismatch|host_input_mismatch)' "$root/rejected.log"
done
rm pipelang.host.json
cp "$root/reviewed" pipelang.lock.json
jq '.dependencies = ["Example@2.0.0"]' "$root/manifest" > pipelang.json
reject "${build[@]}" --offline --output "$root/stale"
test ! -e "$root/stale"
cp "$root/manifest" pipelang.json
jq '.packages[0].sources[0].path = "../escape.pipe"' "$root/reviewed" > pipelang.lock.json
reject pipelang package install --offline
grep -Fq package.unsafe_inventory "$root/rejected.log"
cp "$root/reviewed" pipelang.lock.json
blob=$(jq -r '.packages[0].sources[0].sha256' pipelang.lock.json)
printf 'corrupt' > "$HOME/.cache/pipelang/packages/local/blobs/$blob"
reject pipelang package install --offline
grep -Fq package.corrupt_blob "$root/rejected.log"
cmp "$root/reviewed" pipelang.lock.json

# A new exact version may be selected explicitly after the prior version was withdrawn.
registry="$root/registry"
"$root/operator" pack "$registry/source" Example@1.0.1 team "$digest" -
openssl dgst -sha256 -sign "$registry/admin/publisher.key" \
    -out "$registry/source/release.sig" "$registry/source/release"
"$root/operator" promote "$registry/admin" local "$registry/source" "$origin" \
    "$registry/mirror" Example@1.0.1 publish
pipelang package add Example@1.0.1 --publisher team --origin "$origin"
jq -e '.dependencies == ["Example@1.0.1"]' pipelang.json
jq -e '.packages[0].version == "1.0.1"' pipelang.lock.json
pipelang package install --cache "$root/new-cache" --origin "$origin"

# Resolve a direct dependency whose imported library is only present transitively.
printf '%s' team > "$registry/admin/Other.owner"
cp "$repo/workflows/release/assets/packages/TransitiveOther.pipe" "$registry/source/src/Api.pipe"
"$root/operator" pack "$registry/source" Other@1.0.0 team "$digest" Example@1.0.1
openssl dgst -sha256 -sign "$registry/admin/publisher.key" \
    -out "$registry/source/release.sig" "$registry/source/release"
"$root/operator" promote "$registry/admin" local "$registry/source" "$origin" \
    "$registry/mirror" Other@1.0.0 publish
jq '.publishers += [{"name":"Other","publisher":"team"}] | .dependencies = ["Other@1.0.0"]
    | .sdk_imports = {libraries: ["PipeLang.Json"]}' \
    "$root/manifest" > pipelang.json
pipelang package update --origin "$origin"
jq -e '[.packages[].name] == ["Example","Other"] and .packages[1].dependencies == ["Example@1.0.1"]' pipelang.lock.json
pipelang package install --origin "$origin" --cache "$root/transitive-cache"
grep -Fxq downloads=2 .pipelang/install.receipt
jq -e --arg digest "$digest" '.libraries[0] == {sdk_library: "PipeLang.Json", sdk_manifest_sha256: $digest}
    and (.libraries | length) == 3' .pipelang/references.json
# The original consumer imports Example directly, but only Other is declared.
reject "${build[@]}" --offline --cache "$root/transitive-cache" --output "$root/undeclared" \
    --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" --sdk-manifest-sha256 "$digest"
grep -Fq "undeclared package import project -> Example@1.0.1" "$root/rejected.log"
test ! -e "$root/undeclared"
cp "$repo/workflows/release/assets/packages/TransitiveConsumer.pipe" src/Consumer.pipe
"${build[@]}" --offline --cache "$root/transitive-cache" --output "$root/transitive" \
    --sdk-prefix "$sdk" --sdk-manifest "$model/sdk-manifest.json" --sdk-manifest-sha256 "$digest"
"$root/transitive"

bash "$repo/workflows/release/assets/scripts/test-local-packages.sh" \
    "$repo" "$root" "$sdk" "$digest" "${native[@]}"

# A fresh author supplies intent only. No JSON, keys or digests are required.
mkdir "$root/new-library"
(
    cd "$root/new-library"
    init=(package init NewLibrary --author Team --license MIT --repository https://example.org/library)
    reject pipelang "${init[@]}" --version ../invalid
    test ! -e pipelang.json

    pipelang "${init[@]}"
    test -s README.md
    cp pipelang.json "$root/initial-manifest"
    reject pipelang "${init[@]}"
    cmp pipelang.json "$root/initial-manifest"
    cp "$repo/workflows/packages/assets/consumer/Consumer.pipe" src/
    pipelang package install --offline
    reject pipelang package pack --publisher team
    grep -Fq "package.unresolved_import NewLibrary@0.1.0 Consumer.pipe -> Example" "$root/rejected.log"
    cp "$repo/workflows/release/assets/packages/Other.pipe" src/Consumer.pipe
    pipelang package install --offline
    pipelang package pack --publisher team
    test ! -e release.sig
    jq -e --arg digest "$digest" '.sdk_sha256 == $digest and .package.name == "NewLibrary"
        and .package.version == "0.1.0" and .package.authors == ["Team"]' pipelang.json
    jq -e --arg digest "$(sha256sum src/Consumer.pipe | cut -d' ' -f1)" \
        '.sources == [{path:"Consumer.pipe",sha256:$digest}]' library.json
    reject pipelang package describe
)

# A source library refresh cannot modify the original or create publication files.
cp -R "$repo/sdk/libraries/packages" "$root/library"
(
    cd "$root/library"
    pipelang package describe
    cmp library.json "$repo/sdk/libraries/packages/library.json"
    printf '\n' >> src/PackageClient.pipe
    pipelang package describe
    jq -e --arg digest "$(sha256sum src/PackageClient.pipe | cut -d' ' -f1)" \
        'any(.sources[]; .path == "PackageClient.pipe" and .sha256 == $digest)' library.json
    test ! -e release
    cp library.json "$root/refreshed"
    ln -s ../library.json src/Unsafe.pipe
    reject pipelang package describe
    cmp library.json "$root/refreshed"
)

# The installed trust root cannot be substituted or a missing floor reset.
mkdir "$root/untrusted"
(
    cd "$root/untrusted"
    cp "$registry/project/local.pem" pipelang-production.pem
    reject pipelang package add Other --origin "$origin"
    grep -Fq package.incomplete_trust "$root/rejected.log"
    test ! -e pipelang-production.floor
    printf 0 > pipelang-production.floor
    reject pipelang package add Other --origin "$origin"
    grep -Fq registry.untrusted_channel "$root/rejected.log"
    test ! -e pipelang.lock.json
)

# Select the sole active version and bind only reachable libraries from the approved publisher.
mkdir "$root/discovery"
(
    cd "$root/discovery"
    cp "$registry/project/local.pem" .
    printf 0 > local.floor
    reject pipelang package add Other --registry local --origin "$origin"
    reject pipelang package add Other --publisher unknown --registry local --origin "$origin"
    test ! -e pipelang.json
    pipelang package add Other --publisher team --registry local --origin "$origin"
    jq -e '.dependencies == ["Other@1.0.0"] and
        (.publishers | sort_by(.name)) == [{name:"Example",publisher:"team"},{name:"Other",publisher:"team"}]' pipelang.json
    jq -e '[.packages[].name] == ["Example","Other"]' pipelang.lock.json
    pipelang package install --origin "$origin" --cache "$root/discovered"
    pipelang package install --offline --cache "$root/discovered"
    grep -Fxq downloads=0 .pipelang/install.receipt
)

# Sign variations of the fixture index without altering the original registry.
mkdir -p "$root/variations/indexes" "$root/selection"
(
    cd "$root/selection"
    cp "$registry/project/local.pem" .
    index="$origin/indexes/$(cat "$origin/current")"
    channel="$root/variations"
    select_index() {
        local pointer
        pointer=$(sha256sum candidate | cut -d' ' -f1)
        cp candidate "$channel/indexes/$pointer"
        openssl dgst -sha256 -sign "$registry/admin/signing.key" \
            -out "$channel/indexes/$pointer.sig" candidate
        printf %s "$pointer" > "$channel/current"
        printf 0 > local.floor
    }

    add=(package add Other --registry local --publisher team --origin "$channel")
    cp "$index" candidate
    sed -n 's/^Other@1.0.0 /Other@2.0.0 /p' "$index" >> candidate
    select_index
    reject pipelang "${add[@]}"
    grep -Fq package.ambiguous_version "$root/rejected.log"

    sed 's/^Example@1.0.1 team /Example@1.0.1 unexpected /' "$index" > candidate
    select_index
    reject pipelang "${add[@]}"
    grep -Fq package.publisher_or_sdk "$root/rejected.log"
    test ! -e pipelang.json
    test ! -e pipelang.lock.json

    sed "s/ $digest / $source_digest /g" "$index" > candidate
    select_index
    reject pipelang "${add[@]}"
    grep -Fq package.different_sdk "$root/rejected.log"
    test ! -e pipelang.json
    pipelang "${add[@]}" --bind-host
    jq -e --arg sdk "$digest" --arg source "$source_digest" \
        '.host_sdk_sha256 == $sdk and .source_sdk_sha256 == $source' pipelang.host.json
    pipelang package install --offline --cache "$root/discovered"
    printf '\n' >> pipelang.lock.json
    reject pipelang package install --offline --cache "$root/discovered"
    grep -Fq package.host_input_mismatch "$root/rejected.log"
)

# Packing creates no signature and needs no publisher credentials.
mkdir -p "$root/author/src"
cd "$root/author"
cp "$repo/workflows/release/assets/packages/Other.pipe" src/Api.pipe
# Exercise multiple TLS writes for a single source object.
printf "%70000s\n" "" >> src/Api.pipe
printf 'Package documentation.\n' > README.md
jq '.dependencies = [] | .publishers = [] | .package = {
    name: "Other", version: "1.0.0", description: "Standalone library", authors: ["Example"],
    license: "MIT", keywords: ["sample"], repository: "https://example.org/source",
    homepage: "https://example.org", readme: "README.md"
}' "$root/manifest" > pipelang.json
pipelang package update
jq -e '.dependencies == [] and .packages == []' pipelang.lock.json
pipelang package install --offline
pipelang package pack --publisher team
test ! -e release.sig
jq -e --rawfile readme README.md '.readme_text == $readme and .package.name == "Other"' release.json
grep -Fq " $(sha256sum release.json | cut -d' ' -f1)" release
# Operate an independent registry using only the relocated CLI.
admin="$root/custom"
channel=(--admin "$admin" --registry local)
reject pipelang package init-registry --admin "$admin" --registry pipelang-production
pipelang package init-registry "${channel[@]}"
reject pipelang package init-registry "${channel[@]}"
authorize=(pipelang package authorize "${channel[@]}" --name Other --publisher team)
"${authorize[@]}" --public-key "$registry/admin/team.pem"
reject "${authorize[@]}" --public-key "$admin/local.pem"
publish=(pipelang package publish "${channel[@]}" --primary "$root/public" --mirror "$root/mirror" --identity Other@1.0.0)
reject "${publish[@]}"
printf 'Changed readme.\n' >> README.md
reject pipelang package sign --key "$registry/admin/publisher.key" --publisher team
grep -Fq package.release_changed "$root/rejected.log"
test ! -e release.sig
pipelang package sign --key "$registry/admin/publisher.key" --publisher team
openssl dgst -sha256 -verify "$registry/admin/team.pem" -signature release.sig release
printf ' ' >> release.json
reject "${publish[@]}"
pipelang package sign --key "$registry/admin/publisher.key" --publisher team
"${publish[@]}"
cmp "$root/public/current" "$root/mirror/current"
printf "%s" example-custom > "$admin/profile"
mkdir "$admin/profile.objects"
upload=(--origin "$root/public" --account 00000000000000000000000000000000
    --previous - --profile "$admin/profile")
reject pipelang package upload "${channel[@]}" "${upload[@]}" --bucket pipelang-packages-production
grep -Fq registry.invalid_bucket "$root/rejected.log"
reject pipelang package upload "${channel[@]}" "${upload[@]}" --bucket example-custom
test ! -e "$admin/profile.objects/current"
"$root/operator" operator upload "$PWD" "$model/sdk-manifest.json" "$admin" local \
    "${upload[@]}" --bucket example-custom
cmp "$root/public/current" "$admin/profile.objects/current"
previous=$(cat "$root/public/current")
"${publish[@]}"
test "$(cat "$root/public/current")" != "$previous"
"$root/operator" operator upload "$PWD" "$model/sdk-manifest.json" "$admin" local \
    --origin "$root/public" --account 00000000000000000000000000000000 \
    --previous "$previous" --profile "$admin/profile" --bucket example-custom
cmp "$root/public/current" "$admin/profile.objects/current"
mkdir "$root/reader"
(
    cd "$root/reader"
    cp "$admin/local.pem" "$admin/local.floor" .
    pipelang package add Other@1.0.0 --publisher team --registry local --origin "$admin/profile.objects"
    pipelang package install --origin "$admin/profile.objects" --cache "$root/custom-cache"
    pipelang package install --offline --cache "$root/custom-cache"
)
reject pipelang package add Example@1.0.1 --publisher team --origin "$origin" --registry local
cp "$registry/project/local.pem" .
printf '0' > local.floor
pipelang package add Example@1.0.1 --publisher team --origin "$origin"
jq -e '.package.name == "Other" and .dependencies == ["Example@1.0.1"]' pipelang.json
