#!/usr/bin/env bash
set -eu

# CTest starts a private X server and session bus for this test.
: "${DISPLAY:?missing virtual display}"
: "${XAUTHORITY:?missing virtual display credentials}"
case "$XAUTHORITY" in
    */xvfb-run.*/Xauthority) ;;
    *) echo "Run via CTest on Xvfb" >&2; exit 1 ;;
esac

expect_saves() {
    for attempt in {1..100}; do
        if [ "$(xdotool getwindowname "$window")" = "Saves: $1" ]; then
            return
        fi
        sleep 0.02
    done
    echo "Expected $1 activations" >&2
    exit 1
}

for theme in light dark; do
    "$1" "$theme" > "$theme.log" &
    process=$!
    trap 'kill "$process" 2>/dev/null || true' EXIT
    window=$(xdotool search --all --sync --onlyvisible --pid "$process" --name '^Saves: 0$' | head -1)
    xdotool windowfocus --sync "$window"
    xdotool key Tab
    xdotool key Return
    expect_saves 1
    xdotool key space
    expect_saves 2
    xdotool mousemove --window "$window" 4 4 click 1
    expect_saves 2
    xdotool mousemove --window "$window" 90 45 click 1
    expect_saves 3
    kill "$process"
    wait "$process" || true
    trap - EXIT
    diff -u <(printf 'Saves: 1\nSaves: 2\nSaves: 3\n') "$theme.log"
done
