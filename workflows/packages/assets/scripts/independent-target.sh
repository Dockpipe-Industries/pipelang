#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Match both the runner and the network-isolated container to the requested host.
select_independent_target() {
    local host=$1 expected=$2
    if [[ "$host" != "Linux $expected" ]]; then
        echo "Disconnected SDK host $host differs from Linux $expected" >&2
        return 1
    fi
    case "$host" in
        "Linux x86_64")
            target=linux-x64
            configuration=linux-x86_64
            ;;
        "Linux aarch64")
            target=linux-arm64
            configuration=linux-aarch64
            ;;
        "Linux riscv64")
            target=linux-rv64gc-hosted
            configuration=linux64-riscv64
            ;;
        *)
            echo "Unsupported disconnected SDK host $host" >&2
            return 1
            ;;
    esac
    printf 'Disconnected SDK target %s with OpenSSL %s\n' "$target" "$configuration"
}
