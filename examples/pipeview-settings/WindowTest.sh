#!/usr/bin/env bash
set -eu

# Never inject input into an inherited desktop session.
case "${XAUTHORITY:-}" in
    */xvfb-run.*/Xauthority) ;;
    *) echo "Run SettingsInput through CTest with xvfb-run" >&2; exit 1 ;;
esac

theme=$2
case "$theme" in
    light)
        paper=ffffff
        accent=174ea6
        soft=dbeafe
        ;;
    dark)
        paper=162338
        accent=a8ceff
        soft=263e60
        ;;
    *) exit 1 ;;
esac

# Sample solid interiors in the private 32-bit little-endian Xvfb image.
expect_pixel() {
    local frame=$1 x=$2 y=$3 expected=$4 actual
    actual=$(od -An -tx4 -N4 -j "$(((y * 540 + x) * 4))" "$frame.pixels" | tr -d ' ')
    if [[ ${actual: -6} != "$expected" ]]; then
        echo "$theme $frame ($x,$y) expected $expected, got $actual" >&2
        exit 1
    fi
}

"$1" "--theme=$theme" &
process=$!
trap 'kill "$process" 2>/dev/null || true' EXIT
window=$(timeout 5 xdotool search --onlyvisible --sync --name '^Profile settings$')
xdotool getwindowgeometry --shell "$window" > geometry.txt
grep -qx WIDTH=540 geometry.txt
grep -qx HEIGHT=648 geometry.txt
xdotool windowfocus --sync "$window"

click_row() {
    xdotool mousemove --window "$window" 120 "$((72 * $1 + 44))" click 1
}

capture() {
    sleep 0.15
    xwd -silent -id "$window" -out "$1.xwd"
    # The private Xvfb screen stores each 540-pixel row as 32-bit pixels.
    tail -c $((540 * 4 * 648)) "$1.xwd" > "$1.pixels"
    dd if="$1.pixels" of="$1.fields" bs=2160 skip=72 count=288 status=none
    dd if="$1.pixels" of="$1.status" bs=2160 skip=504 count=72 status=none
}

different() {
    if cmp -s "$1" "$2"; then
        echo "Expected different pixels in $1 and $2" >&2
        exit 1
    fi
}

capture empty
expect_pixel empty 10 10 "$paper"
expect_pixel empty 470 115 "$paper"
expect_pixel empty 470 400 "$accent"
expect_pixel empty 470 470 "$soft"
click_row 1
capture direct
expect_pixel direct 27 115 "$accent"
click_row 8
capture linked
cmp direct.fields linked.fields
xdotool key shift+Tab Return
capture jumped
cmp direct.fields jumped.fields
different empty.fields jumped.fields
click_row 5
capture missing
different empty.status missing.status
click_row 1
xdotool type --delay 35 'Lee Jones'
xdotool key Tab
xdotool type --delay 35 lee
xdotool key Tab space
click_row 4
click_row 5
capture invalid
different missing.status invalid.status
click_row 2
xdotool type --delay 35 '@example.org'
xdotool key Tab Tab Tab Return
capture saved
expect_pixel saved 43 252 "$accent"
different invalid.status saved.status
different missing.status saved.status
different empty.status saved.status
different empty.fields saved.fields
click_row 1
xdotool key BackSpace
click_row 2
xdotool key BackSpace
click_row 3
click_row 4
capture edited
for row in 1 2 3 4; do
    for frame in saved edited; do
        dd if="$frame.pixels" of="$frame.row" bs=2160 skip=$((row * 72 + 25)) count=30 status=none
    done
    different saved.row edited.row
done
click_row 6
capture restored
cmp saved.fields restored.fields
different saved.status restored.status
xdotool key shift+Tab space
capture again
cmp saved.status again.status
xdotool key Escape
wait "$process"
trap - EXIT
