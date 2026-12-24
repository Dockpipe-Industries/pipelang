# Profile settings

Choose [Settings.pview](Settings.pview) or [Settings.pxml](Settings.pxml)
with the same [Settings.pipe](Settings.pipe) on Native, Qt and HTML. The installed
SDK compiles either source ahead of time. Edit the display name, email
address, email updates and compact layout. Save requires a nonempty name with
no leading space and a single @ between two nonempty parts without spaces.
This is a basic shape check. Cancel restores all four committed values.

The view imports [PipeKit.Controls](https://github.com/Dockpipe-Industries/pipekit/pull/24)
by its locked library name. The view groups the checkboxes and the actions
into separate Rows inside a Column. The feedback follows both rows, and
the final jump targets the first editor outside that group. Native, Qt
and HTML keep focus in declaration order. PipeKit supplies the labelled editors, actions,
feedback and local jump. PipeView checks the model types and compiles
the declarations. Keep setters limited to draft edits because the
browser submits the whole draft and both desktop backends invoke setters as edits happen.
All three accept up to 40 printable ASCII characters per editor. The HTML
binding rejects unsupported encodings, duplicate or unknown fields and
unknown actions.

## Prepare both consumers

Use the [button server prerequisites](../pipeview-button/serve/README.md#build)
for the Linux x64 SDK, link inputs, installed PipeServe.Host at ed6a05f9,
TLS and test identities. Export SDK, SDK_SHA, LINK, LINK_SHA, PIPESERVE, TLS,
TLS_SHA and LLC. Set SOURCE to this example and export OUT as a fresh absolute
path outside the repository. Export PIPEKIT as a fresh writable copy of
packages/PipeKit.Controls from PipeKit commit 6116b57, including tests.
Use the SDK identified by the project manifests. In the consumer workflow
stage the descriptor, then run the rehearsal from the PipeLang root.

```sh
"$SDK/bin/pipelang" package pack --project-root "$PIPEKIT" --publisher pipekit
"$DOCKPIPE_BIN" --workflow-file workflows/packages/settings.yml
```

Settings.pview imports Controls.pxml and Settings.pxml imports Controls.pview.
The rehearsal also compiles both same-format combinations and compares
their generated bindings. It checks both library conversions and rejects
changes to either restored file.

The workflow compiles both views for Native, Qt and HTML, checks equivalent
outputs and exercises [conversion in both directions](../../docs/concepts/pipeview-native-xml.md#packaged-forms-and-conversion).
Set `SETTINGS_VIEW_FORMAT=pxml` in the workflow environment to build the
server from XML. Pass `-DSETTINGS_VIEW_FORMAT=pxml` to CMake for the same
selection on desktop. Both default to pview.

The workflow packs the installed host tree unchanged and compares every
path and digest with its installed descriptor. It signs a disposable local
release for each library and a registry index with separate test identities.
It checks the [controls lock](pipelang.lock.json) independently of the
[server lock](serve/pipelang.lock.json). It rejects a changed cached view
and an invalid index signature and runs the installed PipeKit theme tests. A cold install fills
a private cache. The app then builds offline using [the manifest](serve/pipelang.json)
and the lock. The SDK imports are in the manifest. The compiler restores the
locked sources automatically. No registry upload or public key distribution occurs.

When qualifying a new SDK, update the package's candidate manifest first.
Review the generated manifests and locks under $OUT/desktop and $OUT/project
before changing pins. The workflow stops at the first mismatch. Rerun with
a fresh OUT after each reviewed change.

## Qt on Linux x64

Configure the same project with Qt 6.4 or later, Widgets, D-Bus and the
platform plugins for Wayland and X11. Choose either source format.

```sh
cmake -S "$SOURCE" -B "$OUT/qt" -DCMAKE_PREFIX_PATH="$SDK" -DCMAKE_BUILD_TYPE=Release \
    -DPIPEKIT_CACHE="$OUT/native-cache" -DSETTINGS_BACKEND=qt -DSETTINGS_VIEW_FORMAT=pxml
cmake --build "$OUT/qt" -j1
```

The standalone Qt window uses the platform plugin for the session. Pass
`--theme=light`, `--theme=dark` or `--theme=system` (default). System mode
reads the XDG Settings portal and follows changes, using the Qt palette
when there is no preference. The shared Filament colors come from the
locked controls. No SDL, GTK or Cairo form host is needed.

For input tests add `-DPIPEVIEW_TEST_PLASMA=ON` and use the isolated
environment below. Run `ctest --test-dir "$OUT/qt" -R '^SettingsPlasma$'`
and `ctest --test-dir "$OUT/qt" -R '^SettingsQtX11$'` in separate fresh
containers. The latter uses the Qt xcb plugin directly on private Xvfb.

## Native on Linux x64

Use the installed model SDK, X11, Cairo Xlib and GIO development files.
Install SDL2 development files (2.26 or newer) for direct Wayland support.
In a Wayland session the executable selects SDL's Wayland driver and never
falls back to XWayland on connection failure. Without a Wayland display it
uses Xlib. Configure with `-DPIPEVIEW_WAYLAND=OFF` for an X11-only build.
The input tests need Xvfb, xauth, xdotool, xwd, gsettings and the GNOME
desktop schemas with the color-scheme key.
The portal test also needs dbus-run-session, gdbus and gjs. Its GJS fixture
runs only on a private test bus. Neither backend loads it at runtime.

In a consumer workflow, run the following with absolute paths to the example,
the restored controls cache and the SDK. The desktop build runs offline
and has no PipeServe dependency.

```sh
cmake -S "$SOURCE" -B "$OUT/window" -DCMAKE_PREFIX_PATH="$SDK" -DCMAKE_BUILD_TYPE=Release \
    -DPIPEKIT_CACHE="$OUT/native-cache"
cmake --build "$OUT/window" -j1
ctest --test-dir "$OUT/window" --output-on-failure
```

For the opt-in Plasma test, add `-DPIPEVIEW_TEST_PLASMA=ON` at configure time.
Use a fresh Debian 12 Docker container as an unprivileged user with no
network, capabilities, host display, user configuration or D-Bus sockets.
Include KWin Wayland, plasma-desktop, plasma-workspace-wayland,
plasma-integration, Breeze, xdg-desktop-portal and its KDE backend, dbus-x11,
Mesa software rendering, wayland-utils, procps, x11-utils and ImageMagick.
The test nests KWin on a private Xvfb screen for input injection and captures.
Only the compositor sees this outer display. The client runs with DISPLAY unset.
The test checks protocol messages, both portal values, light and dark pixels,
focus, validation, Save and Cancel. It changes the active test window's
geometry through the private KWin scripting interface and verifies hits
in both layouts. The X11 version uses xdotool directly. Keep the captures private because the
protocol log includes input events.

The X11 tests start a private X server. They use actual key and mouse events and
compare captured regions for validation, edits, rollback and resubmission.
The [X11](../../sdk/pipeview/model/native/forms/Window.pipe) and
[Wayland](../../sdk/pipeview/model/native/forms/Wayland.pipe) loops share
[PipeView input handling](../../sdk/pipeview/model/native/forms/Input.pipe) for Tab, Shift+Tab, printable keys, Backspace, Enter and
Space. Escape closes the window. [PipeView drawing](../../sdk/pipeview/model/native/forms/Draw.pipe) uses Cairo.
Native edits append or remove the last character. Selection, clipboard,
IME, screen reader integration and persistent desktop storage are
outside this example. Resize from 540×504 to 360×648 to stack the two
Rows, then widen the window to restore the original grouping. The desktop
breakpoint for this form is 448 pixels including the side margins.
For scrolling, shrink the window to 540×216 or 360×216. Tab, Shift+Tab
and the jump link reveal the focused control. The wheel scrolls the
viewport without moving focus. Native displays edge marks where more
content is available. Qt uses a vertical scrollbar. The tests edit the
draft, scroll, click Cancel and verify that the saved text returns.

## Windows x64 and macOS arm64

Run the signed rehearsal above with the Linux x64 SDK. It creates two
standalone CMake projects under `$OUT/export-{native,qt}/settings-window-pipeview/portable`.
The export repeats locked offline binding generation. It includes the
typed model, generated adapter and runtime headers. Native also includes
generated C++ from the same PipeLang SDL event loop, input and Cairo drawing
units used on Wayland. The object compiler's `--c-interop-emit-cxx` mode
accepts direct entries only. Platform ABI checks run when the destination
compiler builds the generated sources.

For another source selection use a fresh build directory on Linux.

```sh
cmake -S "$SOURCE" -B "$OUT/export-profile" -DCMAKE_PREFIX_PATH="$SDK" \
    -DPIPEKIT_CACHE="$OUT/native-cache" -DPIPEVIEW_EXPORT_ONLY=ON \
    -DSETTINGS_VIEW_FORMAT=pview -DSETTINGS_BACKEND=native
cmake --build "$OUT/export-profile"
```

Copy only the resulting `settings-window-pipeview/portable` directory to the
test machine. Verify its digest over a trusted channel. Package signing covers
the restored inputs. Treat the generated project as a separate build artifact.
With CMake 3.21.1 or newer and a C++20 compiler, point CMAKE_PREFIX_PATH
at SDL2 (2.26 or newer) and Cairo for Native, or Qt 6.4+ Widgets for Qt.
Build in a fresh directory for each renderer.

```sh
cmake -S portable -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Run `form` or `form.exe` with the renderer's shared libraries and platform
plugins on the runtime search path. Qt 6.8.3 on the macOS 27 SDK still
requests the removed AGL framework. For that combination append
`'-DWrapOpenGL_AGL:STRING=$<0:AGL>'` to the configure command.
Native defaults to light in the portable build and accepts explicit
`--theme=dark` and `--theme=light`. Qt 6.5+ follows color scheme changes.
Linux retains portal and GNOME support. The Linux desktop tests require
X11 or Wayland. Offscreen event tests alone cannot qualify a window server.

## HTML with PipeServe

PipeServe handles HTTPS. The generated PipeView adapter projects escaped markup and dispatches
typed form fields. The application owns the session, draft, committed values
and form receipts. The 64 KiB snapshot limit can bind before the session cap.
Each backend runs an independent instance of the model. Include the
generated `Layout()` rules alongside `Palette()` in the page stylesheet.
CSS container queries stack this form below 384 pixels of content width.

With the test identities and directory described in the button server guide,
run this driver in place of live.mjs. It launches headless Chromium with
JavaScript disabled and checks keyboard traversal, pointer clicks, escaped
values, malformed submissions, validation, refresh, Save and Cancel.

```sh
NODE_EXTRA_CA_CERTS="$TEST/ca.crt" node "$SOURCE/serve/form.mjs" \
    "$OUT/button-serve" "$TEST" "$CERT" "$KEY" "$PLAYWRIGHT"
```

## Filament light and dark

The packaged FilamentLight and FilamentDark styles feed both resolvers.
Launch `"$OUT/window/settings-window"` with no argument or `--theme=system`
to follow the XDG Settings portal at startup and while running. PipeView
uses GNOME color-scheme when the portal is unavailable or has no preference,
then defaults to light. Pass `--theme=dark` or `--theme=light` to keep a fixed
palette. Xvfb tests use private GSettings keyfiles and a private D-Bus
session. They check live changes, fallback, unrelated signals and portal
restart while an unsaved draft has focus.

The browser uses its preferred color scheme. The driver starts in light
mode and changes to dark at a narrow viewport. Append `dark` to the driver
command with a fresh test directory to exercise the whole form starting
in dark mode. Both runs check computed colors with page JavaScript disabled.
