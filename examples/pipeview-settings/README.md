# Profile settings

The installed SDK compiles the same [Settings.pview](Settings.pview) and
[Settings.pipe](Settings.pipe) for both targets. Edit the display name, email
address, email updates and compact layout. Save requires a nonempty name with
no leading space and a single @ between two nonempty parts without spaces.
This is a basic shape check. Cancel restores all four committed values.

The standalone resolvers accept an unstyled, flat Column with up to 16
children. Place a static Label immediately before each TextField. TextField
and Toggle use typed fields and synchronous void setters. A bound string
Label displays the result. Keep setters limited to draft edits because the
browser submits the whole draft and Native invokes setters as edits happen.
Both paths accept up to 40 printable ASCII characters per editor. The HTML
binding rejects unsupported encodings, duplicate or unknown fields and
unknown actions.

## Native on Linux x64

Use the installed model SDK, X11, Cairo Xlib, Xvfb, xauth, xdotool and xwd.
In a consumer workflow, run the following with absolute paths to the example,
a fresh build directory and the SDK.

```sh
cmake -S "$SOURCE" -B "$OUT" -DCMAKE_PREFIX_PATH="$SDK" -DCMAKE_BUILD_TYPE=Release
cmake --build "$OUT" -j1
ctest --test-dir "$OUT" --output-on-failure
```

The test starts a private X server. It uses actual key and mouse events and
compares captured regions for validation, edits, rollback and resubmission.
Window.pipe handles Tab, Shift+Tab, printable keys, Backspace, Enter and
Space. Escape closes the window. Draw.pipe paints the controls with Cairo.
Native edits append or remove the last character. Selection, clipboard,
IME, scrolling, screen reader integration and persistent desktop storage are
outside this example. Use the initial window size for the fixed layout.

## HTML with PipeServe

Use the [button server build and test prerequisites](../pipeview-button/serve/README.md#build).
Set SOURCE to this directory and BUTTON to the pipeview-button directory.
Use a separate private test directory and session file for this model.
After copying this example's serve/src and Settings.pipe into the project,
add the shared application sources before generating bindings.

```sh
for unit in ButtonApplication ButtonServer ButtonSessions SessionClock SaveForms SessionSnapshot; do
    cp "$BUTTON/serve/src/$unit.pipe" "$OUT/project/src/"
done
```

Continue with the same SDK bindings and build commands. PipeServe handles
HTTPS. The generated PipeView adapter projects escaped markup and dispatches
typed form fields. The application owns the session, draft, committed values
and form receipts. The 64 KiB snapshot limit can bind before the session cap.
The two targets run independent instances of the model.

With the test identities and directory described in the button server guide,
run this driver in place of live.mjs. It launches headless Chromium with
JavaScript disabled and checks keyboard traversal, pointer clicks, escaped
values, malformed submissions, validation, refresh, Save and Cancel.

```sh
NODE_EXTRA_CA_CERTS="$TEST/ca.crt" node "$SOURCE/serve/form.mjs" \
    "$OUT/button-serve" "$TEST" "$CERT" "$KEY" "$PLAYWRIGHT"
```
