#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
umask 077

peer=$1
credentials=$2
runner=$3
archive=$4
proof=$5
archive_name=dockpipe-workflow-dockpipe-mcp-0.1.0.tar.gz
archive_digest=60797faa4dd1e3b12636d4d50d4bf076a591521e6278ccca2455ffee8d963bc5
[[ "${archive##*/}" == "$archive_name" ]]
[[ "$runner" == /* && "$archive" == /* ]]
printf '%s  %s\n' 91616ab3d23c1243d29a125989191530bf6e498f3b2a038d159d7b3d5acf4cad "$runner" |
    sha256sum --check --status
printf '%s  %s\n' "$archive_digest" "$archive" | sha256sum --check --status

run_case() (
    scenario=$1
    case_dir="$proof/$scenario"
    mkdir -p "$case_dir/workspace" "$case_dir/cert-dir" "$case_dir/state"
    cd "$case_dir"
    cp "$credentials/server.pem" "$credentials/server.key" "$archive" .
    trust="$credentials/trusted.pem"
    if [[ "$scenario" == untrusted ]]; then
        trust="$credentials/untrusted.pem"
    fi
    if [[ "$scenario" == digest-mismatch ]]; then
        printf '\000' | dd of="$archive_name" bs=1 count=1 conv=notrunc status=none
        if cmp -s "$archive" "$archive_name"; then
            printf '%s\n' "Catalog negative fixture did not change the archive" >&2
            return 1
        fi
    fi

    jq -n --arg name "$archive_name" --arg digest "$archive_digest" --argjson size "$(stat -c %s "$archive")" '{
        schema: 1,
        packages: {workflows: [{name: "dockpipe-mcp", version: "0.1.0", tarball: $name,
            sha256: $digest, size_bytes: $size}]}
    }' > catalog.json

    "$peer" "$scenario" > peer.stdout 2> peer.stderr &
    server=$!
    cleanup() {
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    }
    trap cleanup EXIT

    for ((attempt = 0; attempt < 200; attempt++)); do
        if [[ -f port ]]; then
            break
        fi
        if ! kill -0 "$server" 2>/dev/null; then
            cat peer.stderr >&2
            return 1
        fi
        sleep 0.02
    done
    if [[ ! -f port ]]; then
        cat peer.stderr >&2
        printf '%s\n' "Catalog $scenario did not publish its loopback port" >&2
        return 1
    fi
    port=$(cat port)
    [[ "$port" =~ ^[1-9][0-9]{0,4}$ && "$port" -le 65535 ]]

    installed="$PWD/global/packages/workflows/$archive_name"
    status=0
    (
        cd workspace
        /usr/bin/env -i PATH=/usr/bin:/bin SSL_CERT_FILE="$trust" SSL_CERT_DIR="$case_dir/cert-dir" \
            DOCKPIPE_GLOBAL_ROOT="$case_dir/global" XDG_STATE_HOME="$case_dir/state" \
            /usr/bin/timeout 12s "$runner" package install \
            --remote "https://127.0.0.1:$port/catalog.json" --kind workflow --name dockpipe-mcp \
            --sha256 "$archive_digest"
    ) > cli.stdout 2> cli.stderr || status=$?
    if [[ "$scenario" == trusted && "$status" -ne 0 ]]; then
        cat cli.stderr peer.stderr >&2
        return 1
    fi
    case "$scenario" in
        trusted)
            cat cli.stdout
            printf '%s  %s\n' "$archive_digest" "$installed" | sha256sum --check
            ;;
        untrusted)
            test "$status" -ne 0
            grep -F 'certificate signed by unknown authority' cli.stderr
            test ! -e "$installed"
            ;;
        digest-mismatch)
            test "$status" -ne 0
            grep -F 'package checksum mismatch for dockpipe-mcp' cli.stderr
            test ! -e "$installed"
            ;;
    esac
    status=0
    wait "$server" || status=$?
    trap - EXIT
    if [[ "$status" -ne 0 ]]; then
        cat peer.stderr >&2
        return 1
    fi
    test "$(cat peer.stdout)" = 0
    printf '%s\n' "Catalog $scenario passed"
)

for scenario in trusted untrusted digest-mismatch; do
    run_case "$scenario"
done
