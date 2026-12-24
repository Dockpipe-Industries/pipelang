#!/usr/bin/env bash
set -eu

# Never inject input into an inherited desktop session.
case "${XAUTHORITY:-}" in
    */xvfb-run.*/Xauthority) ;;
    *) echo "Run WindowInput through CTest with xvfb-run" >&2; exit 1 ;;
esac

expect_count() {
    for attempt in {1..100}; do
        if [ "$(wc -l < "$log")" -eq "$1" ]; then
            return
        fi
        sleep 0.02
    done
    echo "Expected $1 saves, got $(wc -l < "$log")" >&2
    exit 1
}

for theme in light dark; do
    log="$theme.log"
    stdbuf -oL "$1" "$theme" > "$log" &
    process=$!
    trap 'kill "$process" 2>/dev/null || true' EXIT
    window=$(timeout 4 xdotool search --onlyvisible --sync --name '^Save$')
    xdotool windowfocus --sync "$window"
    xwd -silent -id "$window" -out "$theme-initial.xwd"

    # Focus must visibly change before an activation is accepted.
    xdotool key Return Tab
    for attempt in {1..50}; do
        xwd -silent -id "$window" -out "$theme-focused.xwd"
        if ! cmp -s "$theme-initial.xwd" "$theme-focused.xwd"; then
            break
        fi
        sleep 0.02
    done
    if cmp -s "$theme-initial.xwd" "$theme-focused.xwd"; then
        echo "Tab did not change the rendered window" >&2
        exit 1
    fi
    expect_count 0
    # Hold past the X server repeat delay. The adapter should see one activation.
    xdotool keydown Return
    sleep 1
    xdotool keyup Return
    expect_count 1
    xdotool key space
    expect_count 2

    # A drag out, an outside click, and an unfocused Space must all be ignored.
    xdotool mousemove --window "$window" 80 40 mousedown 1
    xdotool mousemove --window "$window" 4 4 mouseup 1 click 1
    xdotool key space
    xdotool mousemove --window "$window" 80 40 click 1
    expect_count 3
    xdotool key Return
    expect_count 4
    xdotool key Escape
    wait "$process"
    diff -u <(printf "Save\nSave\nSave\nSave\n") "$log"
    trap - EXIT
    echo "$theme passed Tab, Return, Space, pointer, drag cancellation and Escape"
done
