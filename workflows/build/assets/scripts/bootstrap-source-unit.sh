#!/usr/bin/env sh
# Minimal source bootstrap: one capped unit, no generated program execution.
set -eu
root=$1
output=$2
if [ -n "${3:-}" ]; then
    export TMPDIR="$3/temp" XDG_CACHE_HOME="$3/cache"
fi
group="/sys/fs/cgroup$(cut -d: -f3 /proc/self/cgroup)"
test "$(cat "$group/memory.max")" = 1073741824
test "$(cat "$group/memory.high")" = 734003200
test "$(cat "$group/memory.swap.max")" = 0
test "$(cat "$group/pids.max")" = 128
coordinator=$$
compiler_group=''
stop_bootstrap() {
    trap '' TERM INT
    if [ -n "$compiler_group" ]; then
        /bin/kill -KILL -- "-$compiler_group" 2>/dev/null || kill -KILL "$compiler_group" 2>/dev/null || true
        wait "$compiler_group" || true
    fi
    exit 143
}

# A shell can defer TERM throughout a foreground command. An explicit wait
# is interruptible, so the monitor can stop CMake and its compiler children.
run_cmake() {
    /usr/bin/setsid /usr/bin/cmake "$@" &
    compiler_group=$!
    wait "$compiler_group"
    compiler_group=''
}
trap stop_bootstrap TERM INT
(
    while test -d "$group"; do
        # The contained runner is still being built. Bound its private scratch
        # alongside bootstrap output until the runner can enforce the estate.
        if [ -n "${3:-}" ]; then
            # A compiler may unlink a temporary file during a scan.
            if ! usage=$(du -s -B1 -- "$3" 2>/dev/null); then
                usage=$(du -s -B1 -- "$3") || usage=8589934592
            fi
            if [ "${usage%%[[:space:]]*}" -ge 8589934592 ]; then
                echo 'Bootstrap disk usage unavailable or at the 8 GiB cap' >&2
                kill -TERM "$coordinator"
                exit 1
            fi
        fi
        if test "$(cat "$group/memory.current")" -ge 838860800; then
            kill -TERM "$coordinator"
            exit 1
        fi
        sleep 0.1
    done
) &
monitor=$!
trap 'kill "$monitor" 2>/dev/null || true' EXIT
run_cmake -S "$root/src/native/bootstrap" -B "$output/build" -DCMAKE_BUILD_TYPE=Release
run_cmake --build "$output/build" --parallel 1
