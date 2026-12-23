# Serve the compiled button with PipeServe

This Linux x64 example uses the [installed PipeServe host](https://github.com/Dockpipe-Industries/pipeserve/blob/ed6a05f9c2b410920c3d92625c43119c61494cfa/docs/inbound-host.md).
PipeServe owns the TLS listener, HTTP framing, client certificate allowlist and
response serialization. PipeView generates the HTML and action binding.
ButtonApplication.pipe handles the route and calls the generated adapter
directly. The executable has no renderer path or PipeLang.Processes dependency.

ButtonSessions.pipe keeps a Settings instance per browser session in the
application. On GET, a missing or unknown session starts at zero. The app
reads a fresh UUID from Linux `/proc/sys/kernel/random/uuid` and issues a
host-only `__Host-PipeView` cookie with Secure, HttpOnly, SameSite=Strict
and a rolling Max-Age of 1,800 seconds. It pairs the ID with the verified client fingerprint.
Tabs sharing the same cookie and client identity share a model.

Each page load issues a separate hidden form ID. A valid same-origin POST
commits the Save result and a receipt for that ID in one durable snapshot.
PipeView checks the exact action bytes. Only a fresh submission invokes the
typed binding. Retrying a committed form returns the same 303 redirect to
`/` without dispatching the action or writing another snapshot. The redirected
GET projects the latest count and issues the next form.

The app tracks the six most recent forms per session, including forms
issued by refreshes. This keeps the receipt list bounded even with 256
sessions. Tabs can submit in any order within that window. A form outside
the window or from an unknown sequence returns 409. Reload to get a new
form. A missing or malformed form field returns 400. A failed write before
rename leaves the same form available for retry. Older snapshots acquire
their first form sequence on the next GET.
Clearing cookies starts a fresh session on the next GET. After a reboot, a returning browser
profile needs its saved cookie and the same client certificate. The server
needs the original private directory and a synchronized system clock.

## Application storage

ButtonSessions uses the installed PipeLang.Json codec to save both Saves
and Locked in `sessions.json`. Initialize this file once in the private server
directory for a manual run. The test driver creates its own file.

```sh
(umask 077 && set -C && printf '%s\n' '{"models":{}}' > sessions.json)
```

Keep the file private because it contains session IDs and certificate
fingerprints. Reuse that directory across restarts with just one server at
a time. Startup requires a readable, valid snapshot. For each page load or
save, ButtonSessions calls [File.WriteBytesDurable](../../../docs/concepts/pipelang-direct-native.md#durable-file-replacement)
before updating memory or returning success. The SDK syncs the staging file,
renames it and syncs the parent directory. Failures before rename preserve
the previous model. If the directory sync fails after rename, the app
reports failure and stops serving. Restart from the visible snapshot and
check the count before retrying a save.

This serial demo rewrites the whole file and allows 256 sessions and 64 KiB.
After 30 minutes without a successful GET or save, a session expires.
Rejected requests never extend the deadline. An expired POST returns 403.
The next GET receives a new cookie and a zero count. Startup and successful
writes remove expired records before enforcing capacity. If all 256 sessions
are active the app refuses new ones. Clearing a cookie leaves the previous
record until its idle deadline. There is no background cleanup thread.

The snapshot stores absolute Unix deadlines with a `unix-seconds` clock
marker. SessionClock adds the Linux boot timestamp from `/proc/stat` to
elapsed seconds from `/proc/uptime`. These whole-second fields can differ
from wall time by a second. Suspended and powered-off time count toward
inactivity. A clock correction can affect expiry. Startup discards deadlines
more than 30 minutes ahead of the current time.

For upgrades, start this version once before rebooting. It converts previous
uptime deadlines on the original boot without renewing them. A previous
boot's uptime alone cannot establish how long a session has been idle, so
the app drops those records. Snapshots predating the expiry feature receive
one 30-minute grace period. Provision the directory on persistent storage
that honors flushes. This protects acknowledged saves across a hard shutdown.
A save interrupted before its response may already have committed.

## Build

In a consumer workflow, select absolute paths to
the installed PipeLang SDK (`SDK`), native link SDK (`LINK`), installed
PipeServe host prefix (`PIPESERVE`), TLS provider's native.json (`TLS`),
LLVM llc (`LLC`), the pipeview-button example directory (`SOURCE`) and a fresh build directory
(`OUT`). Supply the verified manifest digests in `SDK_SHA`, `LINK_SHA` and
`TLS_SHA`. The example below pins the host descriptor tested with PipeServe
dev revision ed6a05f9. It uses the OpenSSL provider.

```sh
mkdir -p "$OUT/project/src"
cp "$SOURCE"/serve/src/*.pipe "$SOURCE/Settings.pipe" "$OUT/project/src/"

"$SDK/bin/pipelang-sdk-tool" bindings --view-backend html \
    --sdk-prefix "$SDK" --sdk-manifest "$SDK/share/pipelang-model/sdk-manifest.json" \
    --sdk-manifest-sha256 "$SDK_SHA" --model-compiler "$SDK/bin/pipelang-modelc" \
    --view-compiler "$SDK/bin/pipelang-model-viewc" --namespace button_example \
    --model "$OUT/project/src/Settings.pipe" --view "$SOURCE/Settings.pview" \
    --output-directory "$OUT/bindings"
cp "$OUT/bindings/ModelView.pipe" "$OUT/project/src/"

jq -n --arg sdk "$SDK_SHA" --arg host "$PIPESERVE/share/pipeserve/host" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: ((["Native", "Networking", "Tls", "Json"] | map({
        sdk_library: ("PipeLang." + .), sdk_manifest_sha256: $sdk
    })) + [{
        root: $host,
        descriptor: "library.json",
        sha256: "d364ffe9add308e58a01b2d01f36a25acf0cb26af3801149d158490c5315928b"
    }])
}' > "$OUT/libraries.json"

"$SDK/bin/pipelang" build --project-root "$OUT/project" --project-entry ButtonServer.pipe \
    --source-libraries "$OUT/libraries.json" --sdk-prefix "$SDK" \
    --sdk-manifest "$SDK/share/pipelang-model/sdk-manifest.json" --sdk-manifest-sha256 "$SDK_SHA" \
    --link-sdk "$LINK" --link-sdk-sha256 "$LINK_SHA" --target linux-x64 --profile release \
    --llc "$LLC" --linker /usr/bin/ld --native-dependencies "$TLS" --native-dependencies-sha256 "$TLS_SHA" \
    --entry ButtonDemo.ButtonServer.Run --output "$OUT/button-serve"
```

## Run and verify

Use a fresh private directory with test-only `ca.crt`, `server.crt` and
`server.key` PEM files. The certificate needs IP SAN 127.0.0.1. Supply
`allowed-fingerprint` containing the client certificate's SHA-256 digest
of DER as 64 lowercase hexadecimal bytes without a newline. Keep the
client key separate. Use a client certificate issued by the same test CA.

Run `"$OUT/button-serve" --evaluation-steps-per-segment=524288` from that
directory. The full 256-entry JSON snapshot exceeds the launcher default
of 65,536 evaluation steps. Read the ephemeral
port from listener.port and visit `https://127.0.0.1:PORT/` with the test
client identity. Only a same-origin form POST is accepted. This demo stops
after 64 connection attempts, three consecutive transport failures or
cancellation. Speculative browser connections count toward the limit.

For the automated test, leave the server stopped. Set `TEST` to the fresh
directory above, `CERT` and `KEY` to the absolute client PEM paths and
`PLAYWRIGHT` to the absolute Playwright index.mjs path. Run with Node 24
and headless Chromium installed. From the repository root, use absolute paths
and run the driver as a DockPipe host step in the private test directory.

```sh
export SOURCE OUT TEST CERT KEY PLAYWRIGHT
cat > "$TEST/browser.yml" <<'YAML'
name: button-browser
docker_preflight: false
steps:
  - id: browser
    kind: host
    cwd: repo
    cmd: >-
      env -u DISPLAY -u WAYLAND_DISPLAY NODE_EXTRA_CA_CERTS="$TEST/ca.crt"
      node "$SOURCE/serve/live.mjs" "$OUT/button-serve" "$TEST" "$CERT" "$KEY" "$PLAYWRIGHT"
YAML
"$DOCKPIPE_BIN" --workflow-file "$TEST/browser.yml"
```

The driver opens two isolated Chromium contexts with the same client
certificate and separate cookies. It checks focus and accessible name, then
interleaves Enter, Space and pointer saves in both themes. After an early
TLS disconnect and rejected requests, the light and dark pages must refresh
at five and four saves respectively without another POST. A forced write
failure must return 500 without changing either count. Malformed JSON must
prevent startup.

The driver stops the server, waits for exit and starts a new process in
the same directory. It carries only each context's cookies into a fresh
context so Playwright can bind the client certificate to the new port.
GET must restore five and four saves. Further saves and refreshes must
show six and five. The driver also checks migration of the previous snapshot
format without losing either count.

With the server stopped, the driver adds 254 synthetic records and shortens
the two browser sessions’ remaining lifetimes to eight seconds. Only the
dark session renews. After the real deadline, the light session must receive
403 on POST and start at zero on GET, reusing the expired slot. The driver
then marks 255 records expired while stopped. Startup must retain just the
active dark session at five saves. A further click must advance it to six.
The driver checks cookie clearing and captures focused, restored, expired
and refreshed pages.

The lost-response test in `retry.mjs` forwards one Chromium POST and
withholds its 303. The driver stops the server before the browser receives
a response. After restart it checks the committed count, restores the
original HTML in Chromium and clicks Save twice using the identical POST
body. Both retries must preserve the count. The test also covers a new save,
receipt eviction, independent tabs submitting out of order, retry after a
failed write, and rejection of another session's form.

The driver also checks conversion of uptime deadlines and closes two
persistent Chromium profiles before restarting the server. It expires one
record in the stopped test fixture. Reopening both profiles must recover the
active cookie and count, issue a fresh cookie for the expired session and
allow the active count to advance. This automated check restarts processes.
To verify a full machine reboot, retain the private directory on disk, save in
two profiles and renew only one before reboot. Reopen the profiles at the
new listener port after the idle deadline and before the renewed deadline.
JavaScript runs only in the test driver. Page scripting is disabled and
the server's content security policy blocks scripts.

## Hard shutdown check

Use a disposable Linux VM with a private persistent ext4 disk and a
flush-aware virtual drive. Keep Chromium outside the guest with page
JavaScript disabled and two separate persistent profiles. For each profile,
save once and verify a count of one. In the second profile, save again.
Use the `loseResponse` helper from `retry.mjs` for this second submission.
Pass a callback that kills the disposable VM process from the host and
waits for its exit. The helper intercepts the 303 and aborts the browser
request. Do not sync or unmount the guest disk before killing the VM.

Boot another VM from the same disk before the idle deadline. Keep the
certificate and browser profiles. Check that the second profile already
shows two saves before retry. Use `retryForm` to replay the original form
twice. Both results must show two. A fresh click must advance to three,
and replaying the old form again must leave it at three. The first profile
must still show one.
