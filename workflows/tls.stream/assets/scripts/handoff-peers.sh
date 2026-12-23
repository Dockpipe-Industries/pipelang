#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
application=$1
credentials=$2
# Only the legacy integer entry uses native CRT text line endings.
expected=0
case "$(uname -s)" in
    MINGW*|MSYS*|CLANGARM64*) expected=$'0\r' ;;
esac
cd "$credentials"
printf %s "${3:-exact}" > mode

server=''
cleanup() {
    if [[ -n "$server" ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
}
trap cleanup EXIT

if [[ "${4:-}" == external-server ]]; then
    /usr/bin/openssl s_server -accept 127.0.0.1:0 -naccept 1 -tls1_3 -groups X25519 \
        -cert server.pem -key server.key -www > classical-server.stdout 2> classical-server.stderr &
    server=$!
    port=""
    until [[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]; do
        if ! kill -0 "$server" 2>/dev/null; then
            cat classical-server.stderr >&2
            exit 1
        fi
        port=$(sed -n 's/^ACCEPT 127\.0\.0\.1:\([0-9]*\)$/\1/p' classical-server.stdout)
        sleep 0.02
    done
    test "$port" -le 65535
    output=$("$application" "$port")
    test "$output" = "$expected"
    wait "$server"
    server=""
    exit 0
fi

: > server.stdout
"$application" 0 > server.stdout 2> server.stderr &
server=$!
port=''
until [[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]; do
    if ! kill -0 "$server" 2>/dev/null; then
        cat server.stderr >&2
        exit 1
    fi
    read -r port < server.stdout || true
    sleep 0.02
done
test "$port" -le 65535
case "${3:-exact}" in
    classical-compatible|classical-required)
        peer_status=0
        /usr/bin/openssl s_client -connect "127.0.0.1:$port" -tls1_3 -groups X25519 \
            -verify_return_error -verify_ip 127.0.0.1 -CAfile trusted.pem -quiet \
            </dev/null > classical.stdout 2> classical.stderr || peer_status=$?
        if [[ "$3" == classical-compatible ]]; then
            test "$peer_status" -eq 0
        else
            test "$peer_status" -ne 0
        fi
        wait "$server"
        server=""
        test "$(tail -n 1 server.stdout)" = "$expected"
        exit 0
        ;;
esac
if [[ "${3:-exact}" == cancel || "${3:-exact}" == cancel-upgrade || "${3:-exact}" == cancel-reply || "${3:-exact}" == late-progress ]]; then
    output=$("$application" "$port" --cancel-body-after-ms=1500)
else
    output=$("$application" "$port")
fi
test "$output" = "$expected"
wait "$server"
server=''
test "$(tail -n 1 server.stdout)" = "$expected"
printf '%s\n' 'Installed source TLS peers completed the scenario'
