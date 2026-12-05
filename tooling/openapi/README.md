# Optional OpenAPI exporter

`pipelang-openapi` projects a selected PipeLang service into [OpenAPI 3.1.1](https://spec.openapis.org/oas/v3.1.1.html).
It runs as a separate command against the installed SDK's checked project-mode
artifacts. Install it explicitly. The exporter reads local metadata and writes
JSON to standard output. The service is only needed for the separate live check.

```sh
cmake -S tooling/openapi -B "$proof/exporter" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$proof/plugin"
cmake --build "$proof/exporter" --parallel 1
cmake --install "$proof/exporter"

"$proof/plugin/bin/pipelang-openapi" --version
"$proof/plugin/bin/pipelang-openapi" \
  --contract path/to/routes.json --bindings path/to/checked > openapi.json
```

Generate the checked artifacts with the installed `pipelang_add_model` project
entry point or the equivalent pinned `pipelang-sdk-tool model-bindings` command.
Pass the output directory containing `bindings.json` and `model.json`.
The exporter checks the receipt protocol and the manifest digest. The SDK
owns project selection and type checking.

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
format and are rejected. Unknown and unsupported entries identify their
location in the contract.

The supported authentication declarations are `anonymous` and `mutualTLS`.
The input schema has no credential fields. The emitter uses the declared
authentication scheme name and reads no certificates, grants, or configuration
from the service environment. Only the selected operations and schemas
reachable from their contracts are exported.

Documentation comments in the fixture are intended for the checked
documentation graph in [PipeLang #170](https://github.com/Dockpipe-Industries/pipelang/issues/170).
This checkpoint uses HTTP status labels for response descriptions while the
graph integration is pending. JSON property mapping follows the explicit
fixture wire policy pending the broader typed JSON contract in
[PipeLang #40](https://github.com/Dockpipe-Industries/pipelang/issues/40).
The example keeps its checked source and pinned replay with the exporter for
reference publication in [PipeLang #70](https://github.com/Dockpipe-Industries/pipelang/issues/70).

## Installed consumer and live replay

The hosted Projects shard builds and installs the standalone exporter and runs
a deterministic offline smoke against the installed SDK. Its tooling stays
independent of the SDK payload.


The first proof used exporter 0.1.0, the PipeLang 0.1.0 SDK built from
`78a0466`, and the exact [PipeServe source pin](https://github.com/Dockpipe-Industries/pipeserve/commit/2cd0de087bd585ad0cdd62b09f3cb4f0c0ecdd06).
The SDK manifest SHA-256 was
`16a7d01334afcad6781137d2acac099c61d8bfed061bb9b559bf6138026cb86b` and the
model compiler SHA-256 was
`93eef0f6b2692b9c00bd25eab09cf759fdde88879bdc598a9700e25d2b4acbd9`.
`f99d30a`, the checkpoint base, changes a hosted workflow relative to that SDK's
source.

Set `proof` to an absolute temporary directory, `sdk` to the admitted installed
SDK, and run the tool installation above. Copy the consumer out of the checkout
for the offline check.

```sh
cp -R tests/openapi/consumer "$proof/consumer"
cmake -S "$proof/consumer" -B "$proof/offline" -DCMAKE_PREFIX_PATH="$sdk"
cmake --build "$proof/offline" --target widget-model_generate --parallel 1
node tests/openapi/verify.mjs "$proof/plugin/bin/pipelang-openapi" \
  "$proof/offline/checked" "$proof/consumer/routes.json" "$proof/openapi.json"

npm install --prefix "$proof/validator" --save-exact @redocly/cli@2.11.1 ajv@8.17.1
"$proof/validator/node_modules/.bin/redocly" lint --extends spec "$proof/openapi.json"
"$proof/validator/node_modules/.bin/redocly" build-docs "$proof/openapi.json" \
  --output "$proof/reference.html"
```

The live Linux fixture uses PipeServe's installed OpenSSL build. Configure and
install the pinned checkout with the same `sdk`, explicit OpenSSL header and
library paths, and `-DPIPE_SERVE_BUILD_TESTS=OFF`, using the PipeServe build
instructions. Set `pipeserve` to that install prefix and run the following
from the PipeLang checkout. The client validates request and response shapes
against the generated document with Ajv and compares the actual outcomes.
It uses temporary certificates and an ephemeral loopback port.

```sh
cmake -S "$proof/consumer" -B "$proof/live" \
  -DCMAKE_PREFIX_PATH="$sdk;$pipeserve" -DOPENAPI_WITH_PIPESERVE=ON \
  -DOPENAPI_JSON_INCLUDE_DIRECTORY="$PWD/src/native/third_party/nlohmann"
cmake --build "$proof/live" --parallel 1
node tests/openapi/live.mjs "$proof/live/widget-server" "$proof/openapi.json" \
  "$proof/validator/node_modules/ajv/dist/2020.js"
```
