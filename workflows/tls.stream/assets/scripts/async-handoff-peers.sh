#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
application=$1
credentials=$2
scenario=$3
cd "$credentials"
printf %s "$scenario" > mode

server=''
cleanup() {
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
"$application" 0 "${cancel[@]}" > async-server.stdout 2> async-server.stderr &
server=$!
port=''
while true; do
    read -r port < async-server.stdout || true
    if [[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]; then
        break
    fi
    if ! kill -0 "$server" 2>/dev/null; then
        # The cancellation case can finish between the read and process check.
        read -r port < async-server.stdout || true
        if [[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]; then
            break
        fi
        cat async-server.stderr >&2
        exit 1
    fi
    sleep 0.02
done
test "$port" -le 65535

case "$scenario" in
    accept-cancel|accept-timeout)
        ;;
    handshake-timeout|handshake-cancel)
        exec 8<>"/dev/tcp/127.0.0.1/$port"
        if [[ "$scenario" == handshake-cancel ]]; then
            # The server has to consume the accepted ticket before reporting success.
            sleep 0.15
            printf x >&9
        fi
        read_status=0
        IFS= read -r -t 4 -n 1 byte <&8 || read_status=$?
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
    exchange|read-timeout)
        test "$("$application" "$port")" = 0
        ;;
    read-cancel)
        # Wait for the source client to show it reached its TLS read before signalling.
        test "$("$application" "$port" & client=$!
            sleep 0.35
            printf x >&9
            wait "$client")" = 0
        ;;
    *) exit 2 ;;
esac

if ! wait "$server"; then
    cat async-server.stderr >&2
    exit 1
fi
server=''
test "$(tail -n 1 async-server.stdout)" = 0
printf '%s\n' "Installed async source TLS scenario passed ($scenario)"
