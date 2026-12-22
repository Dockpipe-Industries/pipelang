# Awaited TCP transfers

## Consumer and scope

PipeServe needs an outbound client callable from its asynchronous HTTP application.
DockPipe #483 uses that client to query REST capabilities on behalf of each MCP
caller. PipeLang #183 covers asynchronous TLS hosting. Plain TCP needs equivalent
read and write operations to complete the loopback path.

On SDK 8fcbea2123c8e4a95fd9980051dfc0c9b06dc0f8, a direct await of either
`Tcp.ReadAsync` or `Tcp.WriteAsync` reports an unknown operation. Calling the
synchronous API from a helper correctly fails the transitive blocking check.
Keep that check intact.

## Acceptance

- Direct awaits use the existing TCP worker, absolute deadlines, cancellation
  and partial transfer outcomes. A read must reserve bounded storage before
  consuming input. Retire unused reservations without discarding later values.
- Run the installed TCP workflow after the native build. Exercise the loopback
  exchange in ByteLifetime and the reservation checks in DescriptorContracts,
  including the sanitizer lane. Retain synchronous and parallel coverage.
- Exercise queued and in-flight cancellation, a saturated write, failure recovery
  and shutdown before promoting a new SDK. Check Linux x64, macOS ARM64 and
  Windows x64 separately. Run the PipeServe installed client tests with both
  providers and the actual async WorkflowApi consumer before changing their pins.
