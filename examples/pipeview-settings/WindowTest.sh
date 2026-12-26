#!/usr/bin/env bash
set -eu

# Never inject input into an inherited desktop session.
case "${XAUTHORITY:-}" in
    */xvfb-run.*/Xauthority) ;;
    *) echo "Run SettingsInput through CTest with xvfb-run" >&2; exit 1 ;;
esac

# Never change the user's preferences or contact a running desktop.
store=$(mktemp -d "$PWD/preference.XXXXXXXX")
export GSETTINGS_BACKEND=keyfile XDG_CONFIG_HOME="$store" HOME="$store"
if [[ $2 != portal ]]; then
    export DBUS_SESSION_BUS_ADDRESS=unix:path="$store/no-session"
fi
export G_DEBUG=fatal-criticals
unset GSETTINGS_SCHEMA_DIR
set_scheme() {
    gsettings set org.gnome.desktop.interface color-scheme "$1"
    test "$(gsettings get org.gnome.desktop.interface color-scheme)" = "'$1'"
}

portal_pid=
start_portal() {
    gjs "$(dirname "$0")/PortalFixture.js" &
    portal_pid=$!
    gdbus wait --session --timeout 4 org.freedesktop.portal.Desktop
}

stop_portal() {
    if [[ -n $portal_pid ]]; then
        kill "$portal_pid" 2>/dev/null || true
        wait "$portal_pid" 2>/dev/null || true
        portal_pid=
    fi
}

change_portal() {
    gdbus call --session --dest org.freedesktop.portal.Desktop \
        --object-path /org/freedesktop/portal/desktop \
        --method org.freedesktop.portal.Settings.Change "$1" "$2" >/dev/null
}

mode=$2
arguments=()
case "$mode" in
    portal)
        test -n "${PIPEVIEW_TEST_BUS:-}"
        test "$PIPEVIEW_TEST_BUS" = "$DBUS_SESSION_BUS_ADDRESS"
        theme=dark
        set_scheme prefer-light
        trap stop_portal EXIT
        start_portal
        ;;
    fallback)
        theme=light
        set_scheme prefer-dark
        ;;
    system)
        theme=dark
        arguments=(--theme=system)
        set_scheme prefer-dark
        ;;
    auto)
        theme=dark
        set_scheme prefer-dark
        ;;
    light)
        theme=light
        arguments=(--theme=light)
        set_scheme prefer-dark
        ;;
    dark)
        theme=dark
        arguments=(--theme=dark)
        set_scheme prefer-light
        ;;
    *) exit 1 ;;
esac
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
    actual=$(od -An -tx4 -N4 -j "$(((y * ${5:-540} + x) * 4))" "$frame.pixels" | tr -d ' ')
    if [[ ${actual: -6} != "$expected" ]]; then
        echo "$theme $frame ($x,$y) expected $expected, got $actual" >&2
        return 1
    fi
}

if [[ $mode == fallback ]]; then
    mkdir "$store/empty"
    XDG_DATA_DIRS="$store/empty" XDG_DATA_HOME="$store/empty" "$1" &
else
    "$1" "${arguments[@]}" &
fi
process=$!
trap 'kill "$process" 2>/dev/null || true; stop_portal' EXIT

# XStoreName can make the mapped window searchable before the separate
# UTF-8 property is published. Give both operations one startup deadline.
await_window() {
    local id title previous=
    id=$(xdotool search --onlyvisible --sync --name '^Profile settings$')
    while true; do
        title=$(xprop -id "$id" _NET_WM_NAME)
        if [[ $title == '_NET_WM_NAME(UTF8_STRING) = "Profile settings"' ]]; then
            echo "$id"
            return
        fi
        if [[ $title != "$previous" ]]; then
            echo "Waiting for UTF-8 window title, observed $title" >&2
            previous=$title
        fi
        sleep 0.05
    done
}
export -f await_window
if ! window=$(timeout 5 bash -eu -c await_window); then
    echo "SettingsInput-$mode failed to find a visible window with UTF-8 title 'Profile settings'" >&2
    exit 1
fi
xdotool getwindowgeometry --shell "$window" > geometry.txt
grep -qx WIDTH=540 geometry.txt
grep -qx HEIGHT=504 geometry.txt
xdotool windowfocus --sync "$window"

click_row() {
    xdotool mousemove --window "$window" "${2:-120}" "$((72 * $1 + 44))" click 1
}

capture() {
    sleep 0.15
    xwd -silent -id "$window" -out "$1.xwd"
    # The private Xvfb screen stores each 540-pixel row as 32-bit pixels.
    tail -c $((540 * 4 * 504)) "$1.xwd" > "$1.pixels"
    dd if="$1.pixels" of="$1.fields" bs=2160 skip=72 count=216 status=none
    dd if="$1.pixels" of="$1.status" bs=2160 skip=360 count=72 status=none
}

different() {
    if cmp -s "$1" "$2"; then
        echo "Expected different pixels in $1 and $2" >&2
        exit 1
    fi
}

# Mapping and publishing the title precede the first paint. Check all four
# samples on one frame before using it as the baseline for later comparisons.
expect_empty() {
    expect_pixel empty 10 10 "$paper" &&
        expect_pixel empty 470 115 "$paper" &&
        expect_pixel empty 222 330 "$accent" &&
        expect_pixel empty 470 330 "$soft"
}

await_frame() {
    local frame=$1 attempt
    shift
    for attempt in {1..20}; do
        capture "$frame"
        if "$@" 2>/dev/null; then
            return
        fi
    done
    "$@"
}

await_paper() {
    await_frame "$1" expect_pixel "$1" 10 10 "$2"
}

await_frame empty expect_empty
# The gutter is outside both actions, even though it shares their line.
click_row 4 270
capture gutter
cmp empty.status gutter.status
click_row 1
capture direct
expect_pixel direct 27 115 "$accent"
click_row 6
capture linked
cmp direct.fields linked.fields
xdotool key shift+Tab Return
capture jumped
cmp direct.fields jumped.fields
different empty.fields jumped.fields
click_row 4
capture missing
different empty.status missing.status
click_row 1
capture before_caps
xdotool key Caps_Lock a Caps_Lock
capture caps
xdotool key BackSpace shift+a
capture shifted
cmp caps.fields shifted.fields
different caps.fields before_caps.fields
xdotool key BackSpace
xdotool type --delay 35 'Lee Jones'
# No input or expose request between the write and the new pixels.
capture draft

if [[ $mode == portal ]]; then
    # The initial portal value was dark even though GNOME requested light.
    set_scheme prefer-dark
    change_portal color-scheme 2
    await_paper switched ffffff
    expect_pixel switched 27 115 174ea6
    change_portal contrast 1
    capture unrelated
    cmp switched.pixels unrelated.pixels
    change_portal color-scheme 0
    await_paper neutral 162338
    set_scheme prefer-light
    await_paper gnome ffffff
    change_portal color-scheme 1
    await_paper preferred 162338
    change_portal color-scheme 99
    await_paper unknown ffffff
    change_portal color-scheme 1
    await_paper previous 162338
    stop_portal
    await_paper disconnected ffffff
    start_portal
    await_paper returned 162338
elif [[ $mode == auto || $mode == system ]]; then
    set_scheme prefer-light
    await_paper switched ffffff
    expect_pixel switched 27 115 174ea6
    expect_pixel switched 222 330 174ea6
    set_scheme prefer-dark
    await_paper returned 162338
else
    set_scheme prefer-light
    capture switched
    cmp draft.pixels switched.pixels
    set_scheme prefer-dark
    capture returned
fi
cmp draft.pixels returned.pixels
xdotool key Tab
xdotool type --delay 35 lee
xdotool key Tab space
click_row 3 366
click_row 4
capture invalid
different missing.status invalid.status
click_row 2
xdotool type --delay 35 '@example.org'
xdotool key Tab Tab Tab Return
capture saved
expect_pixel saved 43 252 "$accent"
expect_pixel saved 289 252 "$accent"
different invalid.status saved.status
different missing.status saved.status
different empty.status saved.status
different empty.fields saved.fields
click_row 1
xdotool windowsize --sync "$window" 360 648
sleep .2
xwd -silent -id "$window" -out narrow.xwd
tail -c $((360 * 648 * 4)) narrow.xwd > narrow.pixels
expect_pixel narrow 27 115 "$accent" 360
expect_pixel narrow 43 324 "$accent" 360
expect_pixel narrow 222 400 "$accent" 360
expect_pixel narrow 222 470 "$soft" 360
xdotool key BackSpace
click_row 4
sleep .2
xwd -silent -id "$window" -out narrow-edit.xwd
tail -c $((360 * 648 * 4)) narrow-edit.xwd > narrow-edit.pixels
expect_pixel narrow-edit 43 324 "$paper" 360
click_row 6
xdotool windowsize --sync "$window" 540 504
capture widened
cmp saved.fields widened.fields
click_row 1
xdotool key BackSpace
click_row 2
xdotool key BackSpace
click_row 3
click_row 3 366
capture edited
for row in 1 2 3; do
    for frame in saved edited; do
        dd if="$frame.pixels" of="$frame.row" bs=2160 skip=$((row * 72 + 25)) count=30 status=none
    done
    different saved.row edited.row
done
click_row 4 366
capture restored
cmp saved.fields restored.fields
different saved.status restored.status
xdotool key shift+Tab space
capture again
cmp saved.status again.status
short_capture() {
    sleep .15
    xwd -silent -id "$window" -out "$1.xwd"
    tail -c $((540 * 216 * 4)) "$1.xwd" > "$1.pixels"
}
click_row 1
xdotool windowsize --sync "$window" 540 216
xdotool key BackSpace Tab Tab Tab Tab
short_capture tabbed
expect_pixel tabbed 27 180 "$accent"
xdotool key Tab Tab
short_capture last
expect_pixel last 27 180 "$accent"
expect_pixel last 365 36 "$soft"
xdotool key Return
short_capture first
expect_pixel first 27 43 "$accent"
xdotool click --repeat 8 --delay 30 5
short_capture bottom
expect_pixel bottom 365 36 "$soft"
click_row 0 366
xdotool click --repeat 8 --delay 30 4
short_capture top
dd if=saved.pixels of=saved.name bs=2160 skip=72 count=72 status=none
dd if=top.pixels of=top.name bs=2160 skip=72 count=72 status=none
cmp saved.name top.name
click_row 1
xdotool key shift+Tab
short_capture backwards
expect_pixel backwards 27 180 "$accent"
expect_pixel backwards 365 36 "$soft"
xdotool windowsize --sync "$window" 360 216
sleep .2
xwd -silent -id "$window" -out stacked.xwd
tail -c $((360 * 216 * 4)) stacked.xwd > stacked.pixels
expect_pixel stacked 222 36 "$soft" 360
expect_pixel stacked 27 180 "$accent" 360
xdotool key Return
sleep .2
xwd -silent -id "$window" -out stackedJump.xwd
tail -c $((360 * 216 * 4)) stackedJump.xwd > stackedJump.pixels
expect_pixel stackedJump 27 43 "$accent" 360
xdotool key Escape
wait "$process"
trap - EXIT
