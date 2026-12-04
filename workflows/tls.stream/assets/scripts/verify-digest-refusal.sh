#!/usr/bin/env bash
set -euo pipefail
proof="$1"
shift
read -r original < "$proof/consumer-build/provider-archive.txt"
cp "$original" "$proof/drifted-libssl.a"
printf 'changed\n' >> "$proof/drifted-libssl.a"
if cmake -S "$proof/consumer" -B "$proof/refused-consumer" "$@" \
    "-DOPENSSL_SSL_LIBRARY=$proof/drifted-libssl.a" > "$proof/admission-refusal.txt" 2>&1; then
    exit 1
fi
rg -F 'PipeLang TLS provider digest mismatch for OpenSSL::SSL' "$proof/admission-refusal.txt"
