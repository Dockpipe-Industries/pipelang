# One PipeView settings action

Copy this directory outside the repository. Point CMake's `CMAKE_PREFIX_PATH`
at an installed PipeLangModel 0.1.0 SDK. Configure, build and run CTest in a
consumer workflow. The default target needs only the SDK and a C++20 toolchain.
Set `BUILD_NATIVE_BUTTON=ON` for Linux GTK 3 with pkg-config. Native tests also
need Xvfb, xauth, xdotool, Bash and dbus-run-session. CTest creates a private
display and bus. Run the test through CTest, never against a desktop.

Both hosts compile the same ordinary PipeLang model. Its control ID and label
are fixed ASCII constants. Save increments a counter to make every invocation
observable. It does not persist settings. This example uses the headless
model SDK directly. The existing .pview generator still requires ForgePipe.

* `button-html` prints a complete page. Serve it as text/html on GET. For POST,
  pass the entire form body as a single argument via an argument vector.
  Only the exact body `action=save` dispatches. Each request starts a fresh
  model. The browser owns focus, navigation and theme selection. Opening a
  static file demonstrates rendering only. To test activation, serve both
  methods at the same URL, disable page scripting, Tab to Save and try Enter,
  Space and a click from fresh pages. Expect one POST and “Saves: 1” each time.
* `button-native light` and `button-native dark` paint directly with Cairo.
  GTK owns allocation, clipping, focus, input, accessibility and repainting.
  Only the clicked signal dispatches. The model lives on the UI thread for
  the window lifetime. The window title and stdout report committed counts.
  The test checks the GTK accessible role and name at startup and exercises
  keyboard and pointer activation, including a click outside the control.

Both executables return 2 for invalid input, 3 for cancellation and 1 for
action failure. There is no text input or composition in this slice.
