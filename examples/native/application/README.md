# A relocatable native application

This example targets x64 and ARM64 on Linux, Windows and macOS. Use a
matching installed PipeLang SDK. The Linux commands below use the
corresponding static Linux link SDK, LLVM llc, GNU ld, jq and GNU coreutils.
Use the [package client prerequisites](../../../tooling/packages/README.md).
The default link includes the PipeLang runtime. The resulting program uses
native sockets and finds assets relative to the running executable. It needs no compiler, CMake, shell, registry,
SDK or build cache at runtime.

## Build and move the example

Set `SDK` and `LINK` to absolute directories. Set `SDK_SHA256` and
`LINK_SHA256` to the respective manifest digests from the trusted build
receipts. If starting from a source SDK build, the same
[link preparation](../../../workflows/native.debug/assets/scripts/stage-runtime-sdk.sh)
used by the SDK tests produces the link directory with the matching C++ toolchain.
Run this Bash example from this directory. It creates a disposable locked
project with SDK imports only. For an existing project retain the reviewed
manifest, lock and cache. Omit `--offline` on its first restore.

```bash
set -euo pipefail
work=$(mktemp -d)
mkdir "$work/project"
cp -R src data application.json "$work/project/"
cd "$work/project"
model="$SDK/share/pipelang-model"
provider="$model/native-application/platform.json"
"$SDK/bin/pipelang-sdk-tool" verify --prefix "$SDK" \
    --manifest "$model/sdk-manifest.json" --sha256 "$SDK_SHA256"

"$SDK/bin/pipelang" package init Sample --author Sample --license MIT \
    --repository https://example.org/sample
jq '.sdk_imports = {libraries:["PipeLang.Native","PipeLang.Networking"]}' \
    pipelang.json > project.json
mv project.json pipelang.json

"$SDK/bin/pipelang" build --project-root "$PWD" --project-entry Service.pipe \
    --entry Sample.Service.Run --process-entry --stage application.json \
    --offline --output "$work/output" --profile release \
    --sdk-prefix "$SDK" --sdk-manifest "$model/sdk-manifest.json" \
    --sdk-manifest-sha256 "$SDK_SHA256" --native-dependencies "$provider" \
    --native-dependencies-sha256 "$(sha256sum < "$provider" | cut -d' ' -f1)" \
    --llc /usr/bin/llc --linker /usr/bin/ld --link-sdk "$LINK" \
    --link-sdk-sha256 "$LINK_SHA256"

mv "$work/output" "$work/moved"
(cd "$work/moved" && sha256sum --check --strict SHA256SUMS)
cd /
"$work/moved/sample" --version
"$work/moved/sample" --show
"$work/moved/sample" --port 0
```

The last command prints the selected loopback port. Press Ctrl+C before
the 30-second deadline. It prints `closed` and exits zero. To exercise a
blocked read, connect a silent peer to that port before interrupting.
The CLI owns its syntax, version line, diagnostic and shutdown policy.

## Windows and macOS

The native SDK install builds the same package client and platform binding
using the selected LLVM-MinGW or Xcode C++ toolchain. The installed client
supports `init`, `add`, `update`, `bind-host` and `install` with signed registry
dependencies. See the [desktop prerequisites](../../../tooling/packages/README.md#installed-desktop-client)
for verification tools and certificate bundles. Registry administration and
publishing still require Linux.
No tool fetches another SDK during bootstrap.

Run the repository's `workflows/build/config.yml` and `workflows/release/config.yml`
with the pinned DockPipe CLI. The latter extracts the SDK, prepares a matching
link SDK, and runs [the installed application proof](../../../workflows/release/assets/scripts/test-portable-application.cmake).
It initializes the sample in a private workspace, uses the installed CLI to
generate the lock and host binding, and tests clean, warm and offline builds.
The example source and application descriptor are identical across hosts.

For direct builds use the same project and SDK arguments as above. Select
`--target windows-x64` or `--target windows-arm64`, `--llvm-clang` with the
absolute LLVM-MinGW Clang path and `--linker` with its `ld.lld.exe`. On macOS
select `macos-x64` or `macos-arm64`, Clang and ld, and pass
`--macos-sysroot`, `--macos-sdk-version` and `--dsymutil` from the same Xcode
installation. [Link SDK preparation](../../../sdk/pipeview/model/cmake/StageApplicationTools.cmake)
shows the exact inputs and manifest commands. Keep the manifest digest
from trusted preparation. The linker still validates the emitted object and
all selected inputs. The compiler retains its existing `--llc` option.

## Process entry

`--process-entry` selects a public static method taking
`(Array<string>, CancellationToken)` and returning `Result<int,string>`
or its async `Task` form. The compiler rejects other signatures. The argument array excludes argv[0] and preserves
every remaining argument, including empty values and launcher flags.
The usual UTF-8, argument limits and `PIPELANG_APPLICATION_STEPS` apply.

A successful value from 0 through 255 becomes the exit status with no
implicit output. An out-of-range value reports an error and exits 1.
Failures and unhandled cancellations retain their diagnostics and statuses
1 and 2. Handle cancellation after cleanup to request a graceful zero.
Without this option integer results still print and succeed with status 0.

On Windows the launcher reads UTF-16 argv and converts each argument to
UTF-8. An attached console maps Ctrl+C and Ctrl+Break to the shutdown
token. Inherited Ctrl+C suppression still applies. The scoped handler is
removed on exit. Detached applications and Windows services have no console
notification guarantee. There is no service control handler. Console close,
logoff, forced termination and OS shutdown can end the process without
cleanup. Replacing the console resets the OS handler table.

On Linux and macOS, after launcher option validation, before converting argv or starting the
entry, the launcher installs handlers for SIGINT then SIGTERM. Until each
handler is installed the inherited disposition applies. Inherited signal
masks are unchanged. A lock-free flag records even a request received before
the watcher starts. The watcher polls every 5 ms and cancels only the explicit
token once. Repeated signals coalesce. No signal handler calls application
code, allocates, writes a descriptor or interrupts cleanup. Cancellation is
cooperative and does not force a return. The watcher stops and joins before
the token source is destroyed. Scoped handlers restore previous dispositions
in reverse order, including during startup failure and exception unwinding.
A signal after restoration follows the original disposition.

## Application staging

`--stage FILE` selects a project-root manifest by name and turns `--output`
into a **new directory** below an existing physical parent. Use a private
project and output parent with a stable directory tree throughout the build.
The installed package client retains the normal project and cache leases.
The compiler links in private storage. The PipeLang packaging library copies
the executable, any sibling runtime supplied by the linker and only declared
assets into a sibling staging tree. With `--linux-shared-runtime` the matching
link SDK and [host ABI prerequisites](../../../docs/concepts/pipelang-direct-native.md)
still apply. OS libraries are host prerequisites.

A Windows bundle appends `.exe` when needed. Debug PDB and dSYM outputs
remain private to the build. Case aliases, trailing dots, device names,
symbolic paths and Windows reparse points fail admission.

The [v1 manifest](application.json) selects the executable's file name and
up to 128 data paths, each with a lowercase SHA-256 of the source bytes.
Use `sha256sum data/core-tools.v1.json` when reviewing an asset update.
Paths are project-relative and retain their layout beside the executable.
Names use ASCII letters, digits, underscore, dot and hyphen. No leading dot
or hyphen. Components are at most 128 bytes, paths at most 256 bytes and 16
components. The manifest is limited to 64 KiB and each copied file to 256 MiB.
Links, missing files, conflicting outputs and the reserved `SHA256SUMS`
name fail staging. The tool verifies the private copies before the exclusive
rename. Failure before that commit leaves no final directory. After the rename,
scratch cleanup failure produces a warning on standard error and staging
still succeeds. The published directory is complete and needs no retry.

Keep a trusted copy or digest of `SHA256SUMS` when transporting the tree.
It covers the executable, runtime companions and data. Verify it before
launch. It detects changed and missing contents, provides no signature and
does not check extra files or permission changes. The application resolves
data relative to its own executable. It decides how to handle missing data.
