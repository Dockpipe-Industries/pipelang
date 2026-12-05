# Standalone installed JSON qualification

[PipeLang #148](https://github.com/Dockpipe-Industries/pipelang/issues/148)
adds invocation-owned JSON reader and output services to ordinary native
projects. The [JSON source-library guide](../../../sdk/libraries/json/README.md#standalone-native-projects)
documents acquisition, cleanup, typed outcomes and rendering limits.

## Linux x64 inputs

The qualification used current `dev` at
`f99d30a115a70b4dc8c6142790f69d96bf84f986`, GCC 11.4, LLVM 15.0.7 and
the repository-pinned DockPipe 0.6.33. Each witness used default
`pipelang build` from the fresh SDK install.

| Artifact | Revision or SHA-256 |
| --- | --- |
| PipeLang installed SDK manifest | `b7d056912b2cfbc24a012f5061bab2a48c0ad63fbe16208b8ffbfa5b214686f6` |
| Linux x64 link SDK manifest | `c14f6d2e60ab84aac07afd301d5427b3fad36de5e55c8b194b72ec8b3fb6d628` |
| [PNP verifier](https://github.com/Dockpipe-Industries/pnp/pull/39) | `39f4e998ae32e4bb989349cb7e81e26ca0a9d45c` |
| PNP NET-201 control JSON | `71dd91feeeb7cbd53c6c4f90df1f20ec17cad032b43c50256b466d5b8c392a3c` |
| [PipeServe wire client](https://github.com/Dockpipe-Industries/pipeserve/pull/18) | `a5d0b3b8e963a35830691cdd0bbadb0b3b70a849` |
| PipeServe common client source manifest | `a34d10c90bee641dec5d5ab75c2b2cfc2b35b5d9a15be787a679c975f44fb96a` |
| PipeServe native client source manifest | `47b175af963865da6d6a89a1c607e9747f2e2b788f9ea840da4bacdd108b6ce7` |
| PipeLang TLS provider manifest used by WireRequest | `69d15ff58989671b1988355a5c8707b56b2e4609bdfb816cadd13944d4de11ff` |
| [DockPipe MCP baseline](https://github.com/Dockpipe-Industries/dockpipe-mcp/pull/6) | `658fc0bb46310b4a6f9ab809d8ae5a9e80a29227` |
| MCP baseline descriptor digest file | `d45e96bb05d84642bb4d3371c317b72cda7423c64aa14ca971de810df153ad15` |
| DockPipe REST runtime executable | `91616ab3d23c1243d29a125989191530bf6e498f3b2a038d159d7b3d5acf4cad` |
| Installed MCP workflow archive | `60797faa4dd1e3b12636d4d50d4bf076a591521e6278ccca2455ffee8d963bc5` |

## PNP NET-201

The [NET-201 verifier script](../../../workflows/native.debug/assets/scripts/verify-net201-standalone.sh)
extracts the pinned PipeLang fixture verifier and its assertions byte for byte
from Git. The added static entry acquires the installed JSON services and calls
the original verifier after a bounded file read. A DockPipe host step ran
the following command against an empty consumer directory.

```sh
bash workflows/native.debug/assets/scripts/verify-net201-standalone.sh \
    "$SDK" "$SDK_SHA256" "$LINK_SDK" "$LINK_SDK_SHA256" "$LLC" \
    "$PNP_CHECKOUT" "$PNP_PROOF"
```

The five invocations passed. They cover the actual control fixture, malformed
JSON and a missing required field, typed read and parse cancellation, valid
decode after negative cases in the same invocation, the inclusive 65,536-byte
read boundary, rejection of byte 65,537 before decoding, and a typed codec
encode/decode round trip. Nine malformed and missing-field pairs precede the
successful decode in one process, exercising cleanup beyond the reader's
eight-document capacity. The monotonic elapsed check measured at most 70 ms
across the five invocations against the original two-second assertion. The
independent process watchdog returned 124 on a controlled overrun. PNP owns
the switch of its repository check to this entry.

## PipeServe MCP discovery

Build `WireRequest` from the pinned PipeServe source using the
[installed client instructions](https://github.com/Dockpipe-Industries/pipeserve/blob/a5d0b3b8e963a35830691cdd0bbadb0b3b70a849/docs/outbound-client.md#ordinary-direct-native-client)
and the PipeLang SDK above. A second DockPipe host step ran the
[MCP discovery script](../../../workflows/native.debug/assets/scripts/verify-mcp-json-discovery.sh).

```sh
bash workflows/native.debug/assets/scripts/verify-mcp-json-discovery.sh \
    "$SDK" "$SDK_SHA256" "$LINK_SDK" "$LINK_SDK_SHA256" "$LLC" \
    "$WIRE_REQUEST" "$MCP_CHECKOUT" "$REST_RUNTIME" "$MCP_ARCHIVE" "$MCP_PROOF"
```

The replay invoked the adapter executable extracted from the checksum-pinned
workflow archive. It used temporary loopback mTLS endpoints and the rebuilt
PipeServe native client. PipeLang traversed discovery objects and arrays,
compared each descriptor to its reparsed canonical form, and checked rendering
bytes after document closure. The replay matched all 129 pinned descriptor
digests. Equality compares decoded member keys independent of insertion order,
ordered array elements and stored scalar values, including number spellings.
Each descriptor runs within its own invocation budget. Inputs and owned
rendered values retain the 1 MiB bound.

The no-Python proof covers live MCP discovery and the descriptor checks. The
complete browser capture comparison still needs a separate incremental JSON
string contract for the large streamed REST image, along with the replay's
remaining setup and catalog migration. Linux ARM64, macOS, Windows and the
full hosted test matrix remain release gates.
