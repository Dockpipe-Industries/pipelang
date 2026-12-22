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
for attempt in {1..40}; do
    kill -0 "$app"
    screen
    # Locate the solid interior of the Save button independently of decorations.
    bounds=$(convert screen.xwd -fill black +opaque '#174ea6' -morphology Open Square:4 -trim -format '%w %h %X %Y' info: 2>/dev/null)
    read -r width height left top <<< "$bounds"
    if (( width == 476 && height == 48 )); then
        break
    fi
    sleep .1
done
echo "Save bounds $bounds"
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
test "$width $height" = "476 48"
x=$((left - 32))
y=$((top - 374))
click_row() {
    input mousemove --window "$window" "$((x + 120))" "$((y + 72 * $1 + 44))"
    sleep .1
    input click 1
}

capture() {
    sleep .25
    screen
    convert screen.xwd -crop "540x648+$x+$y" +repage "$1.png"
    convert "$1.png" -crop 540x288+0+72 rgb:"$1.fields"
    convert "$1.png" -crop 540x72+0+504 rgb:"$1.status"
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
click_row 5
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
pixel dark 470 400 A8CEFF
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
click_row 4
click_row 5
capture invalid
different missing.status invalid.status
click_row 2
input key shift+2
input type --delay 55 'example.org'
input key Tab Tab Tab Return
capture saved
pixel saved 43 252 174EA6
if [[ $backend != native ]]; then
    pixel saved 43 324 174EA6
fi
different invalid.status saved.status
different empty.status saved.status
click_row 1
input key BackSpace
click_row 3
capture edited
different saved.fields edited.fields
click_row 6
capture restored
cmp saved.fields restored.fields
different saved.status restored.status
if [[ $backend != native ]]; then
    click_row 8
    capture jump
    pixel jump 33 115 174EA6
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
