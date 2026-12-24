#!/bin/bash
# Run in a disposable, offline container without host sockets or user configuration.
set -euo pipefail
if [[ ! -e /.dockerenv || $UID == 0 || -n ${DISPLAY:-}${WAYLAND_DISPLAY:-}${DBUS_SESSION_BUS_ADDRESS:-} ]]; then
    echo "PlasmaTest requires a fresh, unprivileged Docker session" >&2
    exit 1
fi
work=$(mktemp -d "$PWD/plasma.XXXXXXXX")
cd "$work"
export HOME="$work" XDG_RUNTIME_DIR="$work/runtime" XDG_CONFIG_HOME="$work/config"
mkdir -m700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME"
export XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=5 XDG_SESSION_TYPE=wayland
export LIBGL_ALWAYS_SOFTWARE=1
# A private copy needs no file capabilities in a container with all capabilities dropped.
cp "$(command -v kwin_wayland)" "$work/kwin_wayland"
# Keep D-Bus activated services from holding CTest output pipes open.
echo "Plasma evidence in $work"
exec >session.log 2>&1
exec xvfb-run -a -s "-screen 0 1360x900x24 -nolisten tcp" dbus-run-session -- bash -eu -o pipefail -s -- "$1" "${2:-native}" <<'SESSION'
outer=$DISPLAY
printf '[KDE]\nAnimationDurationFactor=0\n' > "$XDG_CONFIG_HOME/kdeglobals"
backend=$2
if [[ $backend == qt-x11 ]]; then
    export XDG_SESSION_TYPE=x11 QT_QPA_PLATFORM=xcb
    dbus-update-activation-environment DISPLAY QT_QPA_PLATFORM XDG_CURRENT_DESKTOP XDG_SESSION_TYPE
    trap 'kill "${app:-}" 2>/dev/null || true' EXIT
else
    KWIN_COMPOSE=Q ./kwin_wayland --x11-display "$outer" --width 1200 --height 800 \
        --no-lockscreen --socket wayland-test >kwin.log 2>&1 &
    kwin=$!
    unset DISPLAY
    export WAYLAND_DISPLAY=wayland-test QT_QPA_PLATFORM=wayland
    for attempt in {1..100}; do
        if [[ -S $XDG_RUNTIME_DIR/$WAYLAND_DISPLAY ]]; then
            break
        fi
        sleep .1
    done
    wayland-info >protocols
    dbus-update-activation-environment WAYLAND_DISPLAY QT_QPA_PLATFORM XDG_CURRENT_DESKTOP XDG_SESSION_TYPE
    plasmashell --no-respawn >shell.log 2>&1 &
    shell=$!
    trap 'kill "${app:-}" "$shell" "$kwin" 2>/dev/null || true' EXIT
    gdbus wait --session --timeout 12 org.kde.plasmashell
fi
/usr/lib/x86_64-linux-gnu/libexec/xdg-desktop-portal-kde >portal.log 2>&1 &
gdbus wait --session --timeout 10 org.freedesktop.impl.portal.desktop.kde
/usr/libexec/xdg-desktop-portal >desktop.log 2>&1 &
gdbus wait --session --timeout 10 org.freedesktop.portal.Desktop

scheme() {
    plasma-apply-colorscheme "$1"
    for attempt in {1..30}; do
        gdbus call --session --dest org.freedesktop.portal.Desktop \
            --object-path /org/freedesktop/portal/desktop \
            --method org.freedesktop.portal.Settings.ReadAll "['org.freedesktop.appearance']" > "$1"
        if grep -q "uint32 $2" "$1"; then
            cat "$1"
            return
        fi
        sleep .1
    done
    exit 1
}

# On Wayland only the outer KWin window receives XTest events.
input() {
    DISPLAY="$outer" xdotool "$@"
}

screen() {
    DISPLAY="$outer" xwd -silent -root -out screen.xwd
}

scheme BreezeLight 2
if pgrep -x Xwayland; then
    exit 1
fi
WAYLAND_DEBUG=client "$1" 2>wayland.log &
app=$!
if [[ $backend == qt-x11 ]]; then
    window=$(timeout 8 xdotool search --onlyvisible --sync --name '^Profile settings$')
else
    window=$(DISPLAY="$outer" xwininfo -root -tree | awk '/KDE Wayland Compositor/ {print $1}')
fi
input windowfocus --sync "$window"
# Find the Save interior even after resizing. The filter excludes thin
# focus borders and the much smaller checked indicators of the same color.
locate_save() {
    local expected=$1 offset=$2
    for attempt in {1..40}; do
        kill -0 "$app"
        screen
        bounds=$(convert screen.xwd -fill black +opaque '#174ea6' -morphology Open Rectangle:25x7 \
            -trim -format '%w %h %X %Y' info: 2>/dev/null)
        read -r width height left top <<< "$bounds"
        if (( width == expected && height == 48 )); then
            x=$((left - 32))
            y=$((top - offset))
            echo "Save bounds $bounds"
            return
        fi
        sleep .1
    done
    echo "Expected Save width $expected, got $bounds" >&2
    exit 1
}

locate_save 230 302
cp "/proc/$app/maps" application.maps
if [[ $backend == native ]]; then
    if grep -E "/lib(gtk|Qt[56])" application.maps; then
        exit 1
    fi
else
    grep -q '/libQt6Widgets' application.maps
    if [[ $backend == qt-x11 ]]; then
        grep -q '/libqxcb.so' application.maps
    else
        grep -q '/libqwayland' application.maps
    fi
fi
click_row() {
    input mousemove --window "$window" "$((x + ${2:-120}))" "$((y + 72 * $1 + 44))"
    sleep .1
    input click 1
}

capture() {
    sleep .25
    screen
    convert screen.xwd -crop "540x504+$x+$y" +repage "$1.png"
    convert "$1.png" -crop 540x216+0+72 rgb:"$1.fields"
    convert "$1.png" -crop 540x72+0+360 rgb:"$1.status"
}

pixel() {
    local actual
    actual=$(convert "$1.png" -format "%[hex:p{$2,$3}]" info:)
    test "${actual:0:6}" = "$4"
}

different() {
    if cmp -s "$1" "$2"; then
        echo "Expected $1 and $2 to differ" >&2
        exit 1
    fi
}

await_theme() {
    for attempt in {1..15}; do
        capture "$1"
        if pixel "$1" 10 10 "$2"; then
            return
        fi
    done
    echo "Timed out waiting for $1 background $2" >&2
    exit 1
}

capture empty
pixel empty 10 10 FFFFFF
click_row 4
capture missing
different empty.status missing.status
click_row 1
input type --delay 55 'Lee Jones'
capture draft
if [[ $backend == native ]]; then
    pixel draft 27 115 174EA6
else
    pixel draft 33 115 174EA6
    # Move off the blinking text cursor before comparing the full draft.
    input key Tab Tab Tab Tab Tab
    capture draftStable
fi
scheme BreezeDark 1
await_theme dark 162338
pixel dark 222 330 A8CEFF
scheme BreezeLight 2
await_theme light FFFFFF
if [[ $backend == native ]]; then
    cmp draft.fields light.fields
    input key Tab
else
    cmp draftStable.fields light.fields
    input key shift+Tab shift+Tab shift+Tab shift+Tab
fi
input type --delay 55 'lee'
input key Tab space
click_row 3 366
click_row 4
capture invalid
different missing.status invalid.status
click_row 2
input key shift+2
input type --delay 55 'example.org'
input key Tab Tab Tab Return
capture saved
pixel saved 43 252 174EA6
pixel saved 289 252 174EA6
different invalid.status saved.status
different empty.status saved.status
# Resize only the private test client. KWin applies frame deltas so server
# decorations do not affect the requested content size.
resize_form() {
    local target=$1 delta=$2 extra=$3 height=$4
    if [[ $backend == qt-x11 ]]; then
        input windowsize --sync "$window" "$target" "$height"
    else
        local script="$PWD/resize-$target-$height.js" handle
        cat > "$script" <<SCRIPT
const client = workspace.activeClient;
const frame = client.frameGeometry;
client.frameGeometry = {
    x: 100, y: 40, width: frame.width + ($delta), height: frame.height + $extra
};
SCRIPT
        handle=$(qdbus org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript "$script" "resize-$target-$height")
        qdbus org.kde.KWin "/$handle" org.kde.kwin.Script.run
    fi
    sleep .3
}

narrow_capture() {
    sleep .25
    screen
    convert screen.xwd -crop "360x648+$x+$y" +repage "$1.png"
}

click_row 1
resize_form 360 -180 144 648
locate_save 296 374
narrow_capture narrow
focus_edge=33
if [[ $backend == native ]]; then
    focus_edge=27
fi
pixel narrow "$focus_edge" 115 174EA6
pixel narrow 43 324 174EA6
pixel narrow 222 470 DBEAFE
input key BackSpace
narrow_capture short
convert narrow.png -crop 200x24+40+104 rgb:narrow.text
convert short.png -crop 200x24+40+104 rgb:short.text
different narrow.text short.text
click_row 4
narrow_capture unchecked
pixel unchecked 43 324 FFFFFF
click_row 6
narrow_capture reset
pixel reset 43 324 174EA6
click_row 1
resize_form 540 180 0 648
locate_save 230 302
capture wide
pixel wide "$focus_edge" 115 174EA6
pixel wide 289 252 174EA6
input key BackSpace
click_row 3
capture edited
different saved.fields edited.fields
click_row 4 366
capture restored
cmp saved.fields restored.fields
different saved.status restored.status
if [[ $backend != native ]]; then
    click_row 6
    capture jump
    pixel jump 33 115 174EA6
fi
# Use the same client origin as the wide window. Three lines fit at once.
short_capture() {
    sleep .25
    screen
    convert screen.xwd -crop "${2:-540}x216+$x+$y" +repage "$1.png"
}

click_row 1
resize_form 540 0 -432 216
short_capture first
pixel first "$focus_edge" 115 174EA6
input key BackSpace
input key Tab Tab Tab Tab
short_capture tabbed
if [[ $backend == native ]]; then
    pixel tabbed 27 180 174EA6
else
    pixel tabbed 33 180 162338
fi
input key Tab Tab
short_capture last
pixel last 365 36 DBEAFE
input key Return
short_capture jumped
if [[ $backend == native ]]; then
    pixel jumped 27 43 174EA6
else
    pixel jumped 33 35 174EA6
fi
input mousemove --window "$window" "$((x + 100))" "$((y + 120))"
input click --repeat 10 --delay 45 5
short_capture bottom
pixel bottom 365 36 DBEAFE
click_row 0 366
input click --repeat 10 --delay 45 4
short_capture top
convert top.png -crop 180x24+40+104 rgb:recovered.text
convert saved.png -crop 180x24+40+104 rgb:saved.text
cmp saved.text recovered.text
click_row 1
input key shift+Tab
short_capture backwards
pixel backwards 365 36 DBEAFE
# Reflow the two rows while the last link is focused. It must stay on screen.
resize_form 360 -180 0 216
short_capture stacked 360
pixel stacked 222 36 DBEAFE
input key Return
short_capture stackedJump 360
if [[ $backend == native ]]; then
    pixel stackedJump 27 43 174EA6
else
    pixel stackedJump 33 35 174EA6
fi
input key Escape
wait "$app"
unset app
if [[ $backend == qt-x11 ]]; then
    exit 0
fi
kill -0 "$kwin" "$shell"
if pgrep -x Xwayland; then
    exit 1
fi
grep -Eq "wl_surface@[0-9]+[.]attach[(]wl_buffer@" wayland.log
for message in xdg_surface.get_toplevel wl_keyboard.key wl_pointer.button; do
    grep -Eq "${message%.*}@[0-9]+[.]${message#*.}[(]" wayland.log
done
SESSION
