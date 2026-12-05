#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
sdk_digest=$2
link_sdk=$3
link_digest=$4
llc=$5
wire=$6
mcp=$7
runtime=$8
archive=$9
proof=${10}
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
assets=$(cd "$(dirname "$0")/.." && pwd -P)
revision=658fc0bb46310b4a6f9ab809d8ae5a9e80a29227
baseline=workflows/acceptance/assets/scripts/legacy-tool-descriptors.sha256.json
adapter_file=workflows/dockpipe-mcp/assets/tooling/bin/dockpipe-mcp

test "$(git -C "$mcp" rev-parse HEAD)" = "$revision"
printf '91616ab3d23c1243d29a125989191530bf6e498f3b2a038d159d7b3d5acf4cad  %s\n' "$runtime" | sha256sum --check
printf '60797faa4dd1e3b12636d4d50d4bf076a591521e6278ccca2455ffee8d963bc5  %s\n' "$archive" | sha256sum --check
"$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$sdk_digest"

umask 077
mkdir "$proof" "$proof/src" "$proof/served" "$proof/private" "$proof/wire"
git -C "$mcp" show "$revision:$baseline" > "$proof/digests.json"
printf 'd45e96bb05d84642bb4d3371c317b72cda7423c64aa14ca971de810df153ad15  %s\n' "$proof/digests.json" | sha256sum --check
tar -xzf "$archive" -C "$proof" "$adapter_file"
cp "$assets/standalone-json/McpDescriptors.pipe" "$proof/src/McpDescriptors.pipe"
printf '{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Json","sdk_manifest_sha256":"%s"}]}\n' \
    "$sdk_digest" > "$proof/references.json"
"$sdk/bin/pipelang" build --project-root "$proof" --project-entry McpDescriptors.pipe \
    --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
    --sdk-manifest-sha256 "$sdk_digest" --target linux-x64 --profile release --entry NativeProof.StandaloneJson.McpDescriptors.Run \
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$proof/json-replay"

credentials="$proof/private"
(
    cd "$credentials"
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 1 \
        -subj /CN=StandaloneMcpJsonFixture -keyout ca.key -out ca.crt
    printf '%s\n' 'subjectAltName=IP:127.0.0.1' 'extendedKeyUsage=serverAuth' > server.ext
    printf '%s\n' 'extendedKeyUsage=clientAuth' > client.ext
    for identity in server client; do
        openssl req -new -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
            -subj "/CN=$identity" -keyout "$identity.key" -out "$identity.csr"
        openssl x509 -req -in "$identity.csr" -CA ca.crt -CAkey ca.key -CAcreateserial \
            -days 1 -extfile "$identity.ext" -out "$identity.crt"
    done
    openssl x509 -in client.crt -outform DER -out client.der
) > "$proof/certificates.log" 2>&1
fingerprint=$(sha256sum "$credentials/client.der" | cut -d' ' -f1)

# Use the capabilities from the pinned inventory witness with task-private state.
cat > "$proof/capabilities.json" <<JSON
{
  "enable": [
    "activity.read", "scope.read", "sessions.read", "workspaces.read", "catalog", "workflows.read", "workflows.run",
    "packages.read", "packages.catalog", "packages.install", "packages.remove", "packages.clone", "dependencies.review",
    "files.read", "files.write", "git.read", "git.write", "git.publish",
    "environments", "environments.write", "environments.apply", "environments.access.preview", "system",
    "containers.read", "containers.control", "remote", "desktop", "terminal", "browser", "mcp.admin.read"
  ],
  "scoped_remote_state": "$proof/scoped"
}
JSON

runtime_pid=
adapter_pid=
close_services() {
    if [[ -n "$adapter_pid" ]]; then
        kill "$adapter_pid" 2>/dev/null || true
        wait "$adapter_pid" 2>/dev/null || true
    fi
    if [[ -n "$runtime_pid" ]]; then
        kill "$runtime_pid" 2>/dev/null || true
        wait "$runtime_pid" 2>/dev/null || true
    fi
}
trap close_services EXIT

caller=$(openssl rand -hex 24)
operator=$(openssl rand -hex 24)
test_environment=(PATH=/usr/bin:/bin "HOME=$proof/private" "XDG_STATE_HOME=$proof/private"
    "DOCKPIPE_GLOBAL_ROOT=$proof/global" GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null)
env -i "${test_environment[@]}" "DOCKPIPE_API_TOKEN=$caller" "DOCKPIPE_API_OPERATOR_TOKEN=$operator" \
    "$runtime" workflow serve --workdir "$proof/served" --capabilities-file "$proof/capabilities.json" \
    --allow-submitted-workflows --allow-cli-invocations > "$proof/runtime.out" 2> "$proof/runtime.err" &
runtime_pid=$!

origin() {
    local listener=$1 scheme=$2
    for ((attempt = 0; attempt < 100; attempt++)); do
        local line
        if IFS= read -r line < "$proof/$listener.out" && [[ "$line" =~ ^$scheme://127\.0\.0\.1:[0-9]+$ ]]; then
            printf '%s\n' "$line"
            return 0
        fi
        sleep 0.1
    done
    cat "$proof/$listener.err" >&2
    return 1
}

runtime_origin=$(origin runtime http)
env -i "${test_environment[@]}" "DOCKPIPE_MCP_TOKEN=$caller" "$proof/$adapter_file" \
    "$credentials/server.crt" "$credentials/server.key" "$credentials/ca.crt" "$fingerprint" "${runtime_origin##*:}" \
    > "$proof/adapter.out" 2> "$proof/adapter.err" &
adapter_pid=$!
adapter_origin=$(origin adapter https)

wire_directory="$proof/wire"
session=
initialized=false
post() {
    local expected=$1 body=$2 actual
    {
        printf '%s\n' "Authorization: Bearer $caller" 'Content-Type: application/json' 'Accept: application/json, text/event-stream'
        if [[ -n "$session" ]]; then
            printf '%s\n' "Mcp-Session-Id: $session"
        fi
        if "$initialized"; then
            printf '%s\n' 'MCP-Protocol-Version: 2025-11-25'
        fi
    } > "$wire_directory/request.headers"
    printf '%s' "$body" > "$wire_directory/request.body"
    actual=$(timeout --kill-after=1s 10s "$wire" POST "$adapter_origin" /mcp full "$wire_directory" \
        "$credentials/ca.crt" "$credentials/client.crt" "$credentials/client.key")
    test "$actual" = "$expected"
}

post 200 '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"standalone-json-replay","version":"1"}}}'
session=$(sed -n 's/^mcp-session-id: \([^[:cntrl:]]*\).*/\1/p' "$wire_directory/response.headers")
initialized=true
post 202 '{"jsonrpc":"2.0","method":"notifications/initialized"}'

seen_names="$proof/seen-names"
mkdir "$seen_names"
verified_count=0
cursor=
for ((page = 0; page < 16; page++)); do
    parameters='{}'
    if [[ -n "$cursor" ]]; then
        [[ "$cursor" =~ ^[a-zA-Z0-9.:_=+/-]+$ ]]
        printf -v parameters '{"cursor":"%s"}' "$cursor"
    fi
    printf -v request '{"jsonrpc":"2.0","id":%d,"method":"tools/list","params":%s}' "$((page + 2))" "$parameters"
    post 200 "$request"
    destination="$proof/page-$page"
    mkdir "$destination"
    cp "$wire_directory/response.body" "$destination/response.json"
    count=$(timeout --kill-after=1s 10s "$proof/json-replay" "$destination/response.json" "$proof/digests.json" "$destination")
    [[ "$count" =~ ^[1-9][0-9]*$ && count -le 129 ]]
    for ((index = 0; index < count; index++)); do
        result=$(timeout --kill-after=1s 10s "$proof/json-replay" "$destination/response.json" "$proof/digests.json" \
            "$destination" "$index")
        test "$result" = 0
        name=$(<"$destination/$index.name")
        [[ "$name" =~ ^dockpipe\.[a-zA-Z0-9_.-]+$ ]]
        if ! mkdir "$seen_names/$name" 2>/dev/null; then
            printf 'Could not record a unique descriptor name: %s\n' "$name" >&2
            exit 1
        fi
        digest=$(<"$destination/$index.digest")
        [[ "$digest" =~ ^[a-f0-9]{64}$ ]]
        if ! printf '%s  %s\n' "$digest" "$destination/$index.json" | sha256sum --check --status; then
            printf 'Canonical descriptor digest differed for %s\n' "$name" >&2
            exit 1
        fi
        verified_count=$((verified_count + 1))
    done
    cursor=$(<"$destination/cursor")
    if [[ -z "$cursor" ]]; then
        break
    fi
done

test -z "$cursor"
test "$verified_count" = 129
printf 'All 129 pinned MCP descriptors match; verified structural roundtrip and canonical SHA-256\n'
sha256sum "$manifest" "$link_sdk/link-sdk.json" "$wire" "$proof/json-replay" "$proof/digests.json" > "$proof/inputs.sha256"
