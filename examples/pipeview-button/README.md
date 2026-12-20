# Compile one PipeView button for two outputs

Copy this directory outside the repository. Configure a Release build in a
consumer workflow with `CMAKE_PREFIX_PATH` set to an installed PipeLangModel
0.1.0 SDK built with view backend selection. Build and run CTest. The default
configuration only requires the SDK and a C++20 toolchain. Set
`BUILD_NATIVE_BUTTON=ON` to add the Cairo image test (pkg-config and Cairo).

Both backends resolve Settings.pview against Settings.pipe at build time.
The view supplies the ID, label, dimensions, enabled getter and clicked
binding. The model counts calls as an observable test result. It does not
persist settings. Each backend has its own generated directory.

## Native compiler proof

`VIEW_BACKEND native` generates direct calls to a clipped surface's fill,
stroke and centered text operations. There is no runtime view parser, widget
toolkit or event lookup by method name. The adapter borrows the model on its
owner thread. The caller supplies control-local coordinates, completed clicks
and non-repeating key activations. The adapter owns focus, hit bounds, theme
colors and admission. A change in focus requests repaint through the return
value of `focus`. The host must redraw after other projection or theme changes.

`button-native` checks the generated adapter and writes light.png and dark.png
in its working directory. It measures 10,000 alternating warm repaints on one
160 by 56 Cairo image after font initialization. The measurement includes
projection, rasterization and the final flush. It excludes PNG encoding,
window presentation and input. Run CTest with verbose output to see the mean.

## Linux x64 window

Set `BUILD_X11_BUTTON=ON` with a NativeObject SDK, Xlib development headers
and Cairo with Xlib support. This also builds the image test. The installed
object compiler checks Window.pipe against the C ABI in Window.h. PipeLang
creates and maps the window, selects events, waits for each event and
resolves key symbols. Window.cpp owns the X connection, window manager
messages, repeat filtering, pointer sequences and Cairo surface. Both native
executables use the same generated SettingsViewAdapter and Cairo primitives.

`button-window light` and `button-window dark` draw the button at a 16-pixel
inset. Tab focuses it. Return, Space and primary clicks activate it. The title
reports the model count. Escape or the window manager close command exits.

Run CTest with Xvfb, xvfb-run, xauth, xdotool, xwd and Bash installed.
WindowInput starts a private X server with TCP disabled. It captures the
window before and after Tab, sends XTEST input and checks the title for each
expected count in both themes. No physical device or OS accessibility bridge
is qualified by this test.

## Standalone HTML

`VIEW_BACKEND html` generates escaped button markup and typed submission
handling. Serve `button-html` stdout as text/html on GET. For POST pass the
complete URL-encoded body as one argument through an argument vector.
The host accepts one action field. The adapter checks its ID and availability
before calling the resolved method. Each request creates a fresh model.
Opening the page as a file exercises rendering only.

For interactive verification serve both methods at the same URL, disable page
scripting, Tab to Save and try Enter, Space and pointer click from fresh pages.
Expect one POST and “Saves: 1” each time. The browser owns focus and navigation.
