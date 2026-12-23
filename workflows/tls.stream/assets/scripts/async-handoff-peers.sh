#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
application=$1
credentials=$2
scenario=$3
# Only the legacy integer entry uses native CRT text line endings.
expected=0
case "$(uname -s)" in
    MINGW*|MSYS*|CLANGARM64*) expected=$'0\r' ;;
esac
cd "$credentials"
printf %s "$scenario" > mode

if [[ "$scenario" == mismatch || "$scenario" == malformed ]]; then
    # The only output must be the final result. A readiness line is a failure.
    output=$("$application" 0)
    test "$output" = "$expected"
    exit 0
fi

server=''
client=''
cleanup() {
    if [[ -n "$client" ]]; then
        kill "$client" 2>/dev/null || true
        wait "$client" 2>/dev/null || true
    fi
    if [[ -n "$server" ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
}
trap cleanup EXIT

cancel=()
if [[ "$scenario" == accept-cancel ]]; then
    cancel=(--cancel-body-after-suspension)
elif [[ "$scenario" == *-cancel ]]; then
    mkfifo cancel-source
    exec 9<>cancel-source
    rm cancel-source
    cancel=(--cancel-body-on-readable-fd=9)
fi

: > async-server.stdout
# macOS ships Bash 3.2, where an empty array is unset under nounset.
"$application" 0 ${cancel[@]+"${cancel[@]}"} > async-server.stdout 2> async-server.stderr &
server=$!
server_line() {
    local number=$1
    local line
    while true; do
        line=$(sed -n "${number}p" async-server.stdout)
        if [[ -n "$line" ]]; then
            printf '%s\n' "$line"
            return
        fi
        if ! kill -0 "$server" 2>/dev/null; then
            # The cancellation case can finish between the read and the process check.
            line=$(sed -n "${number}p" async-server.stdout)
            if [[ -n "$line" ]]; then
                printf '%s\n' "$line"
                return
            fi
            cat async-server.stderr >&2
            return 1
        fi
        sleep 0.02
    done
}

port=$(server_line 1)
[[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]
test "$port" -le 65535

case "$scenario" in
    accept-cancel|accept-timeout)
        ;;
    handshake-cancel)
        exec 8<>"/dev/tcp/127.0.0.1/$port"
        {
            # TLS record, ClientHello header and legacy version.
            printf '\x16\x03\x01\x00\x50\x01\x00\x00\x4c\x03\x03'
            printf '%032d' 0
            # No session ID, two TLS 1.3 cipher suites, and null compression.
            printf '\x00\x00\x04\x13\x01\x13\x02\x01\x00\x00\x1f'
            # TLS 1.3, X25519, ECDSA/RSA signatures, and an empty key-share list.
            printf '\x00\x2b\x00\x03\x02\x03\x04'
            printf '\x00\x0a\x00\x04\x00\x02\x00\x1d'
            printf '\x00\x0d\x00\x06\x00\x04\x04\x03\x08\x04'
            printf '\x00\x33\x00\x02\x00\x00'
        } >&8
        # The server's HelloRetryRequest proves TLS owns the accepted ticket.
        IFS= read -r -N 1 -t 4 record_type <&8
        test "$record_type" = $'\x16'
        printf x >&9
        timeout 4 cat <&8 > handshake-response.bin
        exec 8>&-
        ;;
    handshake-timeout)
        exec 8<>"/dev/tcp/127.0.0.1/$port"
        read_status=0
        IFS= read -r -t 4 -n 1 _ <&8 || read_status=$?
        if [[ "$read_status" != 1 ]]; then
            echo 'Stalled handshake peer received unexpected data' >&2
            exit 1
        fi
        exec 8>&-
        ;;
    unauthenticated)
        # TLS 1.3 can deliver the client alert on its first post-handshake read.
        /usr/bin/openssl s_client -connect "127.0.0.1:$port" -tls1_3 -CAfile trusted.pem \
            -verify_ip 127.0.0.1 -verify_return_error -quiet </dev/null > async-client.stdout 2> async-client.stderr || true
        ;;
    exchange|read-timeout|close-timeout)
        test "$("$application" "$port")" = "$expected"
        ;;
    read-cancel)
        "$application" "$port" > async-client.stdout 2> async-client.stderr &
        client=$!
        test "$(server_line 2)" = 1
        printf x >&9
        if ! wait "$client"; then
            cat async-client.stderr >&2
            exit 1
        fi
        client=''
        test "$(cat async-client.stdout)" = "$expected"
        ;;
    *) exit 2 ;;
esac

if ! wait "$server"; then
    cat async-server.stderr >&2
    exit 1
fi
server=''
test "$(tail -n 1 async-server.stdout)" = "$expected"
printf '%s\n' "Installed async source TLS scenario passed ($scenario)"
