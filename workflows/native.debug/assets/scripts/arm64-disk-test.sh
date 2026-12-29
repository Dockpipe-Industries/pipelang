#!/bin/sh
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -eu
busybox grep -qw pipelang_service_guest /proc/cmdline
test "$(busybox id -u)" = 1200
busybox grep -Eq '^CapEff:[[:space:]]+0+$' /proc/self/status
busybox grep -Eq '^NoNewPrivs:[[:space:]]+1$' /proc/self/status
phase=$1

clean_stop() {
    printf stop > ./command
    "$service" "$1" > output 2> error
    test ! -s error
    test "$(busybox cat output)" = 1
    test "$(busybox cat data/state)" = "stopped $1"
    test "$(busybox ls -A data)" = state
}

for name in static-debug static-release shared-debug shared-release; do
    service="/apps/$name/service"
    cd /work/service
    if [ "$phase" = seed ]; then
        busybox mkdir -p "$name/data"
        printf high > "$name/sensor"
    fi
    cd "$name"
    case "$phase" in
        seed)
            test ! -e data/state
            clean_stop first
            ;;
        interrupt)
            test "$(busybox cat data/state)" = 'stopped first'
            clean_stop second
            ;;
        readonly)
            test "$(busybox cat data/state)" = 'ready first'
            status=0
            "$service" first > /dev/null 2> "/tmp/$name.err" || status=$?
            test "$status" = 1
            test "$(busybox cat "/tmp/$name.err")" = 'file.stage_failed'
            test "$(busybox cat data/state)" = 'ready first'
            ;;
        recover)
            test "$(busybox cat data/state)" = 'ready first'
            status=0
            "$service" second > output 2> error || status=$?
            test "$status" = 1
            test ! -s output
            test "$(busybox cat error)" = 'unclean restart'
            test "$(busybox cat data/state)" = 'ready first'
            echo "PORT-DISK recover $name unclean-refused"
            clean_stop first
            clean_stop second
            ;;
    esac
    echo "PORT-DISK $phase $name"
done

if [ "$phase" = interrupt ]; then
    children=
    for name in static-debug static-release shared-debug shared-release; do
        cd "/work/service/$name"
        printf run > ./command
        "/apps/$name/service" first > output 2> error &
        children="$children $!"
    done
    for name in static-debug static-release shared-debug shared-release; do
        count=0
        while [ "$(busybox cat "/work/service/$name/data/state")" != 'ready first' ]; do
            count=$((count + 1))
            test "$count" -lt 150
            busybox usleep 10000
        done
    done
    busybox sync
    for child in $children; do
        kill -0 "$child"
    done
    echo 'PORT-DISK interrupt synced-active'
    wait
    exit 1
fi
