# Serve the compiled button with PipeServe

This Linux x64 example uses the [installed PipeServe host](https://github.com/Dockpipe-Industries/pipeserve/blob/ed6a05f9c2b410920c3d92625c43119c61494cfa/docs/inbound-host.md).
PipeServe owns the TLS listener, HTTP framing, client certificate allowlist and
response serialization. PipeView generates the HTML and action binding.
ButtonApplication.pipe handles the route and calls the generated adapter
directly. The executable has no renderer path or PipeLang.Processes dependency.

The application owns one Settings instance for the lifetime of its serial
request loop. All admitted clients share the in-memory count. A successful
POST increments it once and returns a 303 redirect to `/`. Following that
redirect and refreshing the page both use GET. Restarting the server resets
the count to zero.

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
    libraries: ((["Native", "Networking", "Tls"] | map({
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

Run `"$OUT/button-serve"` from that directory. Read the ephemeral
port from listener.port and visit `https://127.0.0.1:PORT/` with the test
client identity. Only a same-origin form POST is accepted. This demo stops
after 64 connection attempts, three consecutive transport failures or
cancellation. Speculative browser connections count toward the limit.

For the automated test, leave the server stopped. Set `TEST` to the fresh
directory above, `CERT` and `KEY` to the absolute client PEM paths and
`PLAYWRIGHT` to the absolute Playwright index.mjs path. Run with Node 24
and headless Chromium installed.

```sh
env -u DISPLAY -u WAYLAND_DISPLAY NODE_EXTRA_CA_CERTS="$TEST/ca.crt" \
    node "$SOURCE/serve/live.mjs" "$OUT/button-serve" "$TEST" "$CERT" "$KEY" "$PLAYWRIGHT"
```

The driver starts the server and checks an early TLS disconnect and
rejected requests with a nonzero count. It verifies focus, name and submission
for Enter, Space and two successive clicks in each theme. Reloading after
four and eight saves must preserve the count without sending another POST.
The test writes focused and refreshed screenshots for each theme.
JavaScript runs only in the test driver. Page scripting is disabled and
the server's content security policy blocks scripts.
