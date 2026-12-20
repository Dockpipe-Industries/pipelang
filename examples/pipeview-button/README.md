# Compile one PipeView button for two outputs

Copy this directory outside the repository. Configure a Release build in a
consumer workflow with CMAKE_PREFIX_PATH set to an installed PipeLangModel
0.1.0 NativeObject SDK with both button ABIs. The two PipeLang hosts currently
target Linux x64. A C++20 toolchain compiles the generated bindings. Build
and run CTest. The default builds only the standalone HTML host.

Enable BUILD_X11_BUTTON to test both hosts together. The consumer needs only
CMakeLists.txt, Settings.pipe, Settings.pview, Html.pipe, Html.h, FormTest.cmake,
Window.pipe, Window.h, Draw.pipe and WindowTest.sh. Neither host requires
handwritten C++ application code. BUILD_NATIVE_BUTTON separately enables
the C++ image oracle, which requires pkg-config and Cairo.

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

For a window without handwritten C++ application code, configure with
`BUILD_X11_BUTTON=ON`, `BUILD_HTML_BUTTON=OFF` and `BUILD_NATIVE_BUTTON=OFF`.
Use an installed NativeObject SDK with the PipeView button ABI, pkg-config,
Xlib development headers and Cairo with Xlib support. The HTML consumer and
C++ image test can also be enabled independently.

The installed object compiler builds Window.pipe and Draw.pipe. Window.h
declares the event mask, key state layout and ABI between the two objects.
The SDK generates the C++ entry point and typed model adapter from the
same Settings.pview and Settings.pipe used by the image test. Window.pipe
owns the display, window manager protocol, focus changes, repeat filtering
and pointer sequences. Draw.pipe uses the generated projection to draw text,
background and focus ring. It releases the Cairo context and surface after
each repaint.

`button-window light` and `button-window dark` draw the button at a 16-pixel
inset. Tab focuses it. Return, Space and primary clicks activate it. The window
title shows the label. Each successful action prints the label once to stdout.
Escape or the window manager close command exits. This bounded example needs
XKB detectable repeat, accepts up to 4095 label bytes and runs within the
interop entry's 65,536-step budget. Sustained input can exhaust that budget.

Run CTest with Xvfb, xvfb-run, xauth, xdotool, xwd, stdbuf and Bash installed.
WindowInput starts a private X server with TCP disabled. It captures the
window before and after Tab, sends XTEST input and checks the activation log
in both themes. No physical device or OS accessibility bridge is qualified.

## Standalone HTML

`VIEW_BACKEND html` generates escaped button markup and typed submission
handling. Html.pipe validates the request, dispatches through the generated
adapter and writes the page and CSS. Html.h declares the generated decimal
accessor for Settings.Saves. The host accepts up to 4095 bytes of escaped
button markup and one action field with a maximum 64-byte ID.

Serve `button-html` stdout as text/html on GET. For POST pass the
complete URL-encoded body as one argument through an argument vector.
The adapter checks its ID and availability
before calling the resolved method. Each request creates a fresh model.
Opening the page as a file exercises rendering only.

For interactive verification serve both methods at the same URL, disable page
scripting, Tab to Save and try Enter, Space and pointer click from fresh pages.
Expect one POST and “Saves: 1” each time. The browser owns focus and navigation.

## Serve the form over HTTPS

The optional [PipeServe consumer](serve/README.md) implements the installed
PipeServe application interface in PipeLang. It accepts GET and same-origin
POST at `/` on a mutual-TLS loopback listener. It compiles the generated
`ModelView.pipe` and `Settings.pipe` into the server and renders in process.
The desktop and standalone HTML builds keep their existing dependencies.
