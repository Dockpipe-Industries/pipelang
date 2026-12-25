# Optional OpenAPI exporter

`pipelang-openapi` projects a selected PipeLang service into [OpenAPI 3.1.1](https://spec.openapis.org/oas/v3.1.1.html).
It runs as a separate command against the installed SDK's checked project-mode
artifacts. Install it explicitly. The exporter reads local metadata and writes
JSON. The service is only needed for the separate live check.

```sh
proof=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-openapi.XXXXXXXX")
cmake -S tooling/openapi -B "$proof/exporter" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$proof/plugin"
cmake --build "$proof/exporter" --parallel 1
cmake --install "$proof/exporter"

"$proof/plugin/bin/pipelang-openapi" --version
"$proof/plugin/bin/pipelang-openapi" \
  --contract path/to/routes.json --bindings path/to/checked \
  --docs path/to/documentation.json --output openapi.json
```

`--output` replaces the document only after a successful export. Omit it to
write the validated document to standard output. Published files are owner-only.

Generate the checked artifacts with the installed `pipelang_add_model` project
entry point or the equivalent pinned `pipelang-sdk-tool model-bindings` command.
Pass the output directory containing `bindings.json` and `model.json`, and
emit the [checked public documentation graph](../../docs/concepts/pipelang-documentation.md)
from the same SDK, entry and pinned libraries. Select the service and any
public records whose documentation should appear. The exporter checks the
graph version and rejects a mismatch in SDK, source closure, or library
provenance. The SDK owns project selection and type checking.

## Route contract

The `pipelang.openapi-contract.v1` JSON file selects one service by its qualified
PipeLang type and enumerates the public methods to publish. See the
[widget contract](../../tests/openapi/consumer/routes.json). Use lowercase HTTP
methods, literal or parameterized path segments, and explicit authentication
on each route. A route parameter binds a wire name to a checked method argument.
Map every method argument exactly once. Path parameters are required. Query
parameters may be omitted when their source argument is nullable. A required
argument can also carry one JSON request body on POST, PUT or PATCH.

Each response declares its HTTP status and, if it carries a body, its media type
and checked type. The designated success status must match the checked method
return type. Use `void` for a bodyless success. Statuses with no HTTP payload
use an empty metadata object. The profile supports application/json bodies,
scalars, public record fields, nullable values, lists, and arrays. The required
`json` policy selects identity names, explicit nulls and rejection of unknown
properties. Every selected record field is required on the wire, including
nullable fields. Nested nullable layers would lose information on this wire
format and are rejected. Recursive records and types whose schema exceeds
the supported depth are also rejected. Unknown and unsupported entries
identify their location in the contract.

The supported authentication declarations are `anonymous` and `mutualTLS`.
The input schema has no credential fields. The emitter uses the declared
authentication scheme name and reads no certificates, grants, or configuration
from the service environment. Only the selected operations and schemas
reachable from their contracts are exported.

The exporter looks up each handler by its checked method identity. Include the
declaring type in the graph selection when a service inherits a handler. The
documentation graph provides service and method summaries, remarks,
parameter text, return descriptions, and available record and field summaries.
An optional method `<example>` contains a JSON object with a
`request` payload and `responses` keyed by declared HTTP status. The exporter
checks these public examples against the documented JSON payload shapes.
Use body examples from public fixture data.

JSON property mapping follows the explicit identity and nullable wire policy.
Codec policy integration is tracked with the broader typed JSON contract in
[PipeLang #40](https://github.com/Dockpipe-Industries/pipelang/issues/40).
The example keeps its checked source and pinned replay with the exporter for
reference publication in [PipeLang #70](https://github.com/Dockpipe-Industries/pipelang/issues/70).

## Installed consumer and live replay

The hosted Projects shard builds and installs the standalone exporter and runs
a deterministic offline smoke against the installed SDK. Its tooling stays
independent of the SDK payload.

The package exchange job runs `workflows/test/openapi.yml` on each native
target. It installs the locked tools from `tests/openapi/validator` with
install scripts disabled, lints the installed export and checks the SHA-256
of the rendered HTML after normalizing CRLF. Review the HTML before updating
the expected digest when changing the exporter, fixture or renderer.

Linux also builds the pinned PipeServe source with the distribution socket
provider and replays the mutual TLS cases. The pinned transport uses Linux
`accept4`. Live macOS and Windows qualification remains open.


The replay uses exporter 0.1.0, OpenAPI 3.1.1, the PipeLang 0.1.0 model SDK
with `project-docs`, and the exact
[PipeServe source pin](https://github.com/Dockpipe-Industries/pipeserve/commit/2cd0de087bd585ad0cdd62b09f3cb4f0c0ecdd06).
Record the SDK manifest and model compiler SHA-256 alongside generated
artifacts.

Set `sdk` to the admitted installed SDK and run the tool installation above
to create a fresh proof directory. Start each replay with a fresh directory.
Copy the consumer out of the checkout for the offline check.

```sh
consumer=$(mktemp -d "$proof/consumer.XXXXXXXX")
cp -R tests/openapi/consumer/. "$consumer/"
cmake -S "$consumer" -B "$proof/offline" -DCMAKE_PREFIX_PATH="$sdk"
cmake --build "$proof/offline" --target widget-model_generate --parallel 1
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
manifest_hash=$(cmake -E sha256sum "$manifest" | cut -d ' ' -f 1)
"$sdk/bin/pipelang-sdk-tool" project-docs \
  --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$manifest_hash" \
  --project-root "$consumer" --entry WidgetApi.pipe \
  --select Fixture.Widgets.WidgetApi --select Fixture.Widgets.Widget \
  --select Fixture.Widgets.WidgetDetails --select Fixture.Widgets.WidgetError \
  --select Fixture.Widgets.BaseApi --select Fixture.Widgets.InheritedApi \
  --select Fixture.Widgets.OverridingApi \
  --output "$proof/documentation.json"
node tests/openapi/verify.mjs "$proof/plugin/bin/pipelang-openapi" \
  "$proof/offline/checked" "$proof/documentation.json" \
  "$consumer/routes.json" "$proof/openapi.json"
cmake -E sha256sum "$manifest" "$sdk/bin/pipelang-modelc" "$proof/plugin/bin/pipelang-openapi"

npm install --prefix "$proof/validator" --save-exact @redocly/cli@2.11.1 ajv@8.17.1
"$proof/validator/node_modules/.bin/redocly" lint --extends spec "$proof/openapi.json"
"$proof/validator/node_modules/.bin/redocly" build-docs "$proof/openapi.json" \
  --output "$proof/reference.html"
```

The live Linux fixture uses the PipeServe OpenSSL backend. The local proof
used OpenSSL 3.0.2 and Node.js 24.11.1. Set `ssl_include`, `ssl_arch_include`,
`ssl_library`, and `crypto_library` to absolute paths for the installed OpenSSL
headers and libraries. The client validates request and response shapes against
the generated document with Ajv. It uses temporary certificates and an
ephemeral loopback port.

```sh
pipeserve="$proof/pipeserve-install"
git clone https://github.com/Dockpipe-Industries/pipeserve.git "$proof/pipeserve-source"
git -C "$proof/pipeserve-source" switch --detach 2cd0de087bd585ad0cdd62b09f3cb4f0c0ecdd06
cmake -S "$proof/pipeserve-source" -B "$proof/pipeserve-build" \
  -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_INSTALL_PREFIX="$pipeserve" \
  -DPIPE_SERVE_TLS_BACKEND=OpenSSL -DPIPE_SERVE_BUILD_TESTS=OFF \
  -DPIPE_SERVE_OPENSSL_INCLUDE="$ssl_include" -DPIPE_SERVE_OPENSSL_ARCH_INCLUDE="$ssl_arch_include" \
  -DPIPE_SERVE_OPENSSL_SSL_LIBRARY="$ssl_library" -DPIPE_SERVE_OPENSSL_CRYPTO_LIBRARY="$crypto_library"
cmake --build "$proof/pipeserve-build" --parallel 1
cmake --install "$proof/pipeserve-build"

cmake -S "$consumer" -B "$proof/live" \
  -DCMAKE_PREFIX_PATH="$sdk;$pipeserve" -DOPENAPI_WITH_PIPESERVE=ON \
  -DOPENAPI_JSON_INCLUDE_DIRECTORY="$PWD/src/native/third_party/nlohmann"
cmake --build "$proof/live" --parallel 1
(
  credentials=$(mktemp -d "${TMPDIR:-/tmp}/pipelang-openapi-replay.XXXXXXXX")
  trap 'rm -rf -- "$credentials"' EXIT
  TMPDIR="$credentials" node tests/openapi/live.mjs \
    "$proof/live/widget-server" "$proof/openapi.json" \
    "$proof/validator/node_modules/ajv/dist/2020.js"
)
```
