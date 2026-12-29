#!/bin/sh
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -eu
busybox grep -qw pipelang_service_guest /proc/cmdline
name=$1
cd "/work/$name"
service="/apps/$name/service"
test "$(busybox id -u)" = 1200
busybox grep -Eq '^CapEff:[[:space:]]+0+$' /proc/self/status
busybox grep -Eq '^NoNewPrivs:[[:space:]]+1$' /proc/self/status

expect_failure() {
    expected=$1
    generation=$2
    status=0
    "$service" "$generation" > output 2> error || status=$?
    busybox cat error
    test "$status" = 1
    test ! -s output
    test "$(busybox cat error)" = "$expected"
}

start_service() {
    generation=$1
    printf run > ./command
    "$service" "$generation" > output 2> error &
    child=$!
    count=0
    while [ "$count" -lt 150 ]; do
        if [ -f data/state ] && [ "$(busybox cat data/state)" = "ready $generation" ]; then
            busybox grep -Eq '^Uid:[[:space:]]+1200[[:space:]]+1200[[:space:]]+1200[[:space:]]+1200$' "/proc/$child/status"
            busybox grep -Eq '^CapEff:[[:space:]]+0+$' "/proc/$child/status"
            busybox grep -Eq '^NoNewPrivs:[[:space:]]+1$' "/proc/$child/status"
            return 0
        fi
        busybox usleep 10000
        count=$((count + 1))
    done
    busybox cat error
    exit 1
}

stop_service() {
    printf stop > next
    busybox mv next ./command
    wait "$child"
    test ! -s error
    test "$(busybox cat output)" = 1
    test "$(busybox cat data/state)" = "stopped $generation"
}

echo "PL-PORT $name restricted"
expect_failure file.open_failed first
test ! -e data/state
printf high > sensor
start_service first
stop_service
echo "PL-PORT $name stopped"

# Fill only this guest's 16 KiB tmpfs. A failed atomic replacement
# must leave the previously committed clean marker byte-for-byte intact.
status=0
busybox dd if=/dev/zero of=data/fill bs=4096 count=5 2> full.log || status=$?
test "$status" = 1
busybox grep -F 'No space left on device' full.log
expect_failure file.write_failed second
test "$(busybox cat data/state)" = 'stopped first'
test "$(busybox ls -A data)" = "$(printf 'fill\nstate')"
busybox rm data/fill
echo "PL-PORT $name full"
start_service second
stop_service
echo "PL-PORT $name restarted"

# The parent signals the supervisor only. The PipeLang child receives
# the cooperative stop command and must commit the clean marker.
supervise_service() {
    stop_requested=false
    trap 'stop_requested=true' TERM
    start_service first
    printf '%s\n' "$child" > service.pid
    while [ "$stop_requested" = false ]; do
        kill -0 "$child"
        busybox usleep 10000
    done
    stop_service
}

supervise_service &
supervisor=$!
count=0
while [ ! -s service.pid ]; do
    count=$((count + 1))
    test "$count" -lt 150
    busybox usleep 10000
done
read -r managed_child < service.pid
test "$supervisor" != "$managed_child"
kill -0 "$managed_child"
kill -TERM "$supervisor"
wait "$supervisor"
test ! -e "/proc/$managed_child"
test "$(busybox cat data/state)" = 'stopped first'
start_service second
stop_service
echo "PL-PORT $name supervised"

start_service first
kill -TERM "$child"
status=0
wait "$child" || status=$?
test "$status" = 143
test "$(busybox cat data/state)" = 'ready first'
expect_failure 'unclean restart' second
echo "PL-PORT $name interrupted"
