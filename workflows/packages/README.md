# Package workflow operator

The Linux package tests use a standalone PipeLang program. The installed package
client runs independently of this test workflow and DockPipe.

Build [Workflow.pipe](assets/operator/src/Workflow.pipe) with entry
`PackageWorkflow.Workflow.Run`, project root `workflows/packages/assets/operator`,
its compiler budget and library references. Use a full Linux x64 SDK matching
the manifest digest in `libraries.json`. Provide its verified link SDK, llc
and ld.lld. Stage the matching platform archive beside a copy of
`platform-linux-x64.json` outside the repository and verify both independently.
Pass this descriptor and its reviewed digest as native dependencies. The test
driver needs no signing provider. The older compiler under test has its own
SDK pin in [the harness](../../tooling/packages/libraries.json).

Set `PACKAGE_WORKFLOW_BIN` and `PACKAGE_WORKFLOW_SHA256` from that trusted
build before starting a DockPipe CLI with the trusted executable step.
Use the [harness inputs](../../tooling/packages/README.md#running-the-operator-workflow)
and a fresh private rehearsal path. The default workflow builds the operator
under test, checks the descriptor, cache, admission, resolution, lock and
offline consumer, then rehearses both channels against FixtureTransport.
The separate packages.publish workflow targets two local rehearsal trees.

For direct maintenance set `DOCKPIPE_STEP_CWD` to the physical repository
root and `PIPELANG_APPLICATION_STEPS=33554432`. Use the verified operator
with one literal argument. `pins` emits source from the reviewed public keys
and preserves the historical generated comment for byte compatibility.
`write` regenerates the package library descriptor from source. Review the
diff before accepting rebuilt inputs. `network` runs the isolated
[registry test](../../tooling/packages/README.md#local-registry-verification)
with a disposable signed project, a relocated CLI and a loopback TLS peer.
It refuses externally connected hosts. Never supply production credentials.

The separate disconnected release rehearsal runs on native Linux x64 and
ARM64. It builds the SDK in a loopback-only container, moves the installation
and builds its peer for the selected host. The operator uses the network role
only. Its temporary descriptor records the actual target and freshly built
archive digest. This does not qualify the older pinned x64 build role on ARM64.
