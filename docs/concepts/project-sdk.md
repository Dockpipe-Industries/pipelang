# Pin one development SDK for a project

Install a current PipeLang SDK with the native package client once per host.
From the trusted project root, a maintainer runs the following command with
the full 40-character source commit of a published development SDK.

```sh
pipelang sdk pin <dev-commit>
```

Review and commit the resulting `pipelang.sdk.json`. The
`pipelang.sdk-pin.v1` file contains one revision and the SHA-256 of the
exact release inventory. Updating uses the same command with a new commit.
The initial inventory comes from the official GitHub release over TLS.
Check its digest independently when reviewing the pin. Pinning does not
sign a release or attest to the contents of a package lock.

Run ordinary `pipelang build`, `pipelang bindings` or `pipelang package`
commands from that root. Commands accepting an explicit
`--project-root` use it exclusively when supplied, even if it has no pin. 
There is no walk into parent directories.
Projects without a pin continue to use the invoked SDK. To obtain the
verified installation directory for other tools or CI, run:

```sh
pipelang sdk resolve
```

Use the returned path as a single argument, including when it contains
spaces. The command prints only that path on success. A first invocation
downloads the pinned inventory and the matching archive. The launcher
uses the platform provider of its installed package client, independently
of any cross-compilation target. A release missing the current host fails
explicitly. In particular, five-host releases do not cover Intel macOS.
Choose a release with the required hosts and compatible project features.
No newer release, alternate architecture or source checkout is substituted.

## Cache and offline use

The cache defaults to `pipelang/sdk` under the user cache directory
(`XDG_CACHE_HOME` or `~/.cache` on Unix, `LOCALAPPDATA` on Windows).
Set `PIPELANG_SDK_CACHE` to an absolute private directory to relocate it.
Keep this user-owned executable cache outside untrusted projects and
untrusted shared CI caches. Build only reviewed projects.

Use `pipelang sdk resolve` once online and set `PIPELANG_OFFLINE=1` to
disable subsequent SDK downloads. For disconnected installation, place
the original `sdk-release.json` and `pipelang-sdk-<platform>.tar.gz`
inside the cache's revision directory. The launcher checks the inventory
against the pin and checks the selected archive before extraction. It
verifies the installed manifest and its file inventory on reuse. Remove
the affected revision directory to recover from corruption after stopping
its consumers. This setting controls SDK retrieval only. Package restores
and user programs have their own network policies.

The native launcher handles the dynamic JSON keys with the existing
duplicate-rejecting codec, uses the system curl and tar without a shell,
and publishes a verified staging directory by rename. These steps must
run before the selected compiler exists. The shipped PipeLang.Packages
library validates release identity and archive names and matches the native
platform. Neither CMake nor DockPipe participates in SDK selection.

This does not install LLVM, linkers or system libraries, change the minimum
OS requirements, or create a host binding for a signed package graph.
See [locked installation on another SDK](../../tooling/packages/README.md#installing-one-reviewed-graph-on-another-sdk).
