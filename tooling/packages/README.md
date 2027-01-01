# PipeLang source packages

For the current [six-target register](../../docs/portability.md), distinguish
the installed client from the Linux operator examples below. On macOS and
Windows the client selects native project files for init, add, install, update
and bind-host. All six targets use native file enumeration and hashing for
pack, describe and sign. Signing uses the same explicit OpenSSL selection as
catalog verification. The installed client also uses private native staging for
init-registry, owner leases for authorize and signed local publication for
publish, stage and withdraw. Upload uses private per-transfer scratch space and a pinned destination.
The separate capabilities and stage commands precede dispatch.

Linux, macOS and Windows SDKs install [PipeLang.Packages](../../sdk/libraries/packages/src)
and the `pipelang package` commands built from it. To use the library directly,
reference `PipeLang.Packages`, `PipeLang.Native`, `PipeLang.Json` and `PipeLang.Processes` with the
same installed SDK manifest digest. Import `PipeLang.Packages` in your source. The installed CLI resolves its engine relative to the executable.
There is no DockPipe runtime, project configuration or server dependency.
On Linux the client uses GNU core utilities and findutils, OpenSSL for index verification
and Ubuntu 24.04 curl with OpenSSL for HTTPS. The native compiler still needs its
[normal LLVM and link inputs](../../examples/native/README.md).

## Quick start

Run these commands in a private project directory with a `src` directory.
The official registry supplies the version and publisher through its signed
catalog. When several versions exist, specify an exact one like
`PipeServe.Host@0.1.0`. The CLI never guesses which release to upgrade to.

```sh
pipelang package add PipeServe.Host
pipelang package install
pipelang package install --offline
```

If the signed release targets a different SDK, first qualify the pair and use
`pipelang package add PipeServe.Host --bind-host` for the initial selection.
For a checkout with a reviewed lock, run `pipelang package bind-host`.
The command checks the existing graph and writes `pipelang.host.json` using
the installed SDK. Review the generated binding alongside the lock. Repeat
the explicit selection when adding another dependency to a bound project.
An ordinary install never creates or repairs a binding.

## Develop against a local package

On Linux, macOS and Windows, start with a consumer that already builds
from its reviewed lock. Keep `pipelang.json`, `pipelang.lock.json` and any
`pipelang.host.json` unchanged.
Add these patterns to the consumer's Git ignore rules before creating the file.

```gitignore
pipelang.local.json
.pipelang/
```

For example, while editing PipeServe and a service that uses it, select the
exact identity and publisher from the service's lock. This example assumes a
lock containing `PipeServe.Host@0.1.0` from `pipelang`. Save the following as
`pipelang.local.json` beside the service's manifest, using the actual package
directory on your machine.

```json
{
  "protocol": "pipelang.packages.local.v1",
  "overrides": [
    {
      "identity": "PipeServe.Host@0.1.0",
      "publisher": "pipelang",
      "path": "/work/development/host"
    }
  ]
}
```

The path may be absolute or relative to the file. Use forward slashes on
Windows, for example `C:/work/development/host` or `../host`. Point it at a physical
package directory or a staged copy containing the package's `pipelang.json`
and `src/`. The same format works for a transitive package. List each
replacement once. The directory's package metadata, registry, source SDK,
ordered dependencies and their publisher bindings must match the reviewed
selection. The client reads only that manifest and the flat source inventory.
It never follows nested overrides, looks for a checkout, runs a package
script, builds an upstream project or generates a release.

Review the file and the source before opting in. Run from the service directory.
Use your normal native entry, SDK and link flags in place of `"$@"`.

```sh
pipelang package install --local
jq '.overrides[]' .pipelang/local/restore/install.receipt.json
pipelang build --project-root . --local --offline --output .pipelang/local/bin/service "$@"
```

Each command needs its own `--local`. An ordinary install or build ignores even
a malformed file. A local command first checks the project, lock and optional
host binding. Unknown identities, missing files, links, duplicate names,
unsupported fields and incompatible selections fail the command. Unselected
dependencies use verified restore and must already be cached for offline use.
`--origin` still selects a registry. SDK imports still use the approved host.

The client rescans local sources on every request, verifies each private
copy and prints each local identity and source directory to standard error.
The launcher holds the project lease while publishing the completed snapshot
to `.pipelang/local/restore/`. Linux and macOS exchange directories atomically.
Windows retains the previous snapshot until publication succeeds and recovers
an interrupted replacement on the next local restore. The receipt records
the lock and host SDK hashes, the local paths and separate locked and development descriptor hashes.
Inspect `sources/NAME/library.json` there for individual file hashes. Local
bytes carry no publisher signature. References and binaries stay under
`.pipelang/local/`, separate from ordinary references and the registry cache.

Leave off `--local` and use your normal output path to return to the pinned
selection. Delete `pipelang.local.json` when finished. The private state can
be discarded with no change to the shared cache. CI markers, including
`CI` and `GITHUB_ACTIONS`, block activation even if set to an empty string.
Staging, mutation, packing, signing, publishing and promotion reject the
flag. Never commit a development path or use one to prepare a distribution.

## Author a library

Run in the library directory. Choose the author, license, repository and
publisher for your project. The following values illustrate those choices.

```sh
pipelang package init Example --author "Example Team" --license MIT --repository https://example.org/source
# Add the library's PipeLang files under src and describe them in README.md.
pipelang package pack --publisher team
```

Initialization creates the source directory, preserves an existing README.md
and generates the project and empty lock. The version defaults to `0.1.0`,
the description to the name and the homepage to the repository URL. Set
`--version`, `--description`, `--homepage` or `--registry` to override them.
Existing manifests and release files block initialization. Packing scans the
sources, computes their digests and prepares an unsigned release. Signing
and publication remain separate operations.

For an existing SDK source library, run `pipelang package describe` in the
directory containing its `library.json`. This preserves the library identity,
rebuilds the ordered inventory and writes no release. Review the source diff
and commit the regenerated descriptor. The relocated client test regenerates
the SDK package library in isolation and compares its bytes with the checkout.

## Installing one reviewed graph on another SDK

Keep the original manifest and lock unchanged. When a second SDK has been
qualified against that exact source graph, add a private project input named
`pipelang.host.json`. Use protocol `pipelang.packages.host.v1` and four
lowercase SHA-256 fields. Pin `host_sdk_sha256` to the installed SDK manifest,
`source_sdk_sha256` to the publisher SDK in the lock, `project_sha256` to
the bytes of `pipelang.json` and `lock_sha256` to `pipelang.lock.json`.
Review the binding with the project and refresh it after any input changes.

Only locked install accepts this binding. Package source checks still use the
publisher SDK and the original graph. Compiler references bind SDK libraries
to the host manifest. Add, update, pack and sign retain the original SDK checks.

## Using the installed CLI

Use a private project with a `src` directory. Obtain the registry verification key
and initial rollback floor from the trusted registry operator. For a mounted
registry named `local`, place these files in the project as `local.pem` and
`local.floor`. The following example assumes that the operator has published
`Example@1.0.0` for your SDK and approved the publisher `team`.

```sh
pipelang package add Example@1.0.0 --publisher team --registry local --origin /srv/registry
pipelang package install --origin /srv/registry
pipelang package install --offline
```

Use `--project-root DIR` to work outside the current directory. Omit `--origin`
for HTTPS and configure the CA bundle for custom registries. On first add, omitting
`--registry` selects `pipelang-production`. See [public registries](#public-registries).
A registry must have an active signed index. No signing key is trusted implicitly.

* `add` selects an exact version and resolves it against the signed index.
  Run it again with a different version to upgrade a direct dependency.
  Add records the reachable transitive dependencies of the approved publisher.
  For custom registries select the publisher explicitly. A different publisher
  needs its own approval. Add that dependency with its publisher first.
  Existing name-to-publisher bindings cannot change silently.
* `pipelang.json` contains the protocol, registry, SDK manifest SHA-256,
  exact dependency identities and publisher bindings. The CLI fills in the
  SDK digest. Commit this file with `pipelang.lock.json`, which also records
  the resolved versions, graph edges, descriptor digests, source paths,
  byte counts and SHA-256 checksums. Review both changes as source code.
* `pipelang package update` re-resolves the declared versions after edits.
  Pass `--origin /srv/registry` for the mounted example. Changing an existing
  release in place fails. The manifest and lock are each replaced atomically.
  If interrupted between writes, review the manifest and rerun update.
* `pipelang package install` and `pipelang build --project-root DIR …` restore
  from the lock without resolving newer versions. A missing or inconsistent
  lock fails the build. Both accept `--offline`, `--cache DIR` and `--origin DIR`.
  Use the usual native build flags and omit `--source-libraries` on managed
  projects. Unmanaged projects retain explicit source-library selection.
* Sources are verified on every restore. The cache defaults to
  `$XDG_CACHE_HOME/pipelang/packages` or `$HOME/.cache/pipelang/packages`,
  scoped by registry. Keep it private. The CLI holds exclusive directory
  locks during restore and compilation. Ignore `.pipelang/` in version control.
  This directory contains disposable compiler references and receipts.
  Keep the registry's rollback floor protected across builds.

## Package metadata and signing

A consumer can omit the `package` member of `pipelang.json`. A publisher
includes it alongside the existing registry, SDK pin, dependencies and publisher
bindings. The value of `package` has this shape.

```json
{
  "name": "Example",
  "version": "1.0.0",
  "description": "Source library for the example client.",
  "authors": ["Example contributors"],
  "license": "Apache-2.0",
  "repository": "https://example.org/source",
  "homepage": "https://example.org",
  "keywords": ["client"],
  "readme": "README.md"
}
```

Use a regular UTF-8 file named README, README.md or README.txt at the project
root. The canonical metadata document including README text must fit in 64 KiB.
Use empty arrays for dependencies and publishers if the package has none.
The authors list is descriptive. It never grants publication rights.

```sh
pipelang package pack --publisher pipelang
```

Packing requires no key. It writes `library.json`, `release.json` and `release`.
Review all three files before signing. If the source inputs changed after
packing, signing stops for review of the regenerated release. The signed release row includes the
SHA-256 of the entire `release.json` document, including the README text.
The registry serves it as `blobs/<metadata_sha256>` and publishes the signed
row at `manifests/NAME@VERSION` with its adjacent `.sig`. The signed catalog
and the consumer lock retain that same digest. Never reuse a release version
after changing its metadata.

## Official publishing authority

Both official channels require the publisher ID `pipelang` and a release signature
matching [the pinned publisher key](trust/pipelang.pem). The installed client
and operator each pin distinct channel public keys for staging and production.
Changing a project PEM, owner file or package author cannot replace these pins.
Custom registries retain their independent ownership policy.

Keep the three private keys outside checkouts and SDKs. Only the publisher
needs the release key. Sign a reviewed release in the project directory with
the dedicated publisher key, then transfer the signed files to the operator.

```sh
pipelang package sign --publisher pipelang --key "$PUBLISHER_KEY"
```

For each official admin directory, set `NAME.owner` to `pipelang` without a
newline, supply `pipelang.pem` and the matching `REGISTRY.pem` from `trust/`,
and point `signing.key` at the private key for that registry. Protect the
directory and private files with modes 0700 and 0600 respectively. Both
promotion and upload require the corresponding channel private key. The uploader
rechecks every release signature and metadata digest before contacting R2.
Rotation requires reviewing the new public PEMs, regenerating `OfficialKeys.pipe`
with the [package workflow operator](../../workflows/packages/README.md) in `pins` mode
and distributing rebuilt clients and operators. Never use fixture keys.

Registry signatures protect accepted releases. Cloudflare controls direct
bucket writes independently. Before deployment audit existing account access
and grant separate bucket-scoped write credentials only to the owner.
The local package workflow exercises both channel policies with a disposable
operator build and verifies the actual operator rejects those test keys.

## Development and registry operator tools

The operator and rehearsal commands below are separate from the installed
client. SDK installation compiles the client against the just-built SDK,
then records the final executable in the SDK manifest. Release validation
extracts that archive and tests a signed registry, an explicit upgrade,
cold and offline builds, rejected input and cache corruption.

## Baseline before extension

The latest published SDK was a prerelease, sdk-dev-f4291d75517662f7aa2ecaf9d3feaa8d653e6305.
The Linux x64 archive SHA-256 was b35d6a3b289c5c6db43118dbdc86a8bef951a07379217d269e24dbc67c3afce8.
The host lacked GLIBC_2.38 and GLIBCXX_3.4.32. An offline Ubuntu 24 container ran
the archive with its pinned manifest (processes.json), GNU 13 static link inputs
and LLVM 22.1.2. No stable release was available.

* PipeServe #33 at 6fd886484eac907aeb239d93c93e46810209b43e has source descriptors
  for Client and Client.Native. Copy src/Client/*.pipe into client/src and its
  library.json into client. Use the absolute client root and descriptor SHA-256
  7a8c3650c1d8926463629371246cd6c85231ca9b531a3375bba0cebd0ef81a28 in
  [v1 references](../../docs/concepts/pipelang-projects.md). The installed
  pipelang-sdk-tool project-info with --project-root pointing at tests/native-client-policy,
  --source-root src --entry PolicyContract.pipe and those references admitted the files.
  Adding src/Extra.pipe produced an inventory membership mismatch. Direct native
  build of ClientPolicyTests.PolicyContract.Run returned 0. Client.Native's
  descriptor needs the installed src layout too. This does not qualify #34 or #14.
* PNP dev db13996612be95b82d63a40da4ccd713347ae000 had no .pipe files or library.json.
  PNP #39 c2dc1e7c16a351df931235b33da4fc5c4642a5c4 has check sources only.
  There is no PNP #19 source SDK to install yet. #5 owns general publication.
* The minimal probes pipelang package resolve and pipelang-sdk-tool package-lock
  reported unknown commands. The v1 references require preprovisioned roots.
  The baseline did not demonstrate descriptor generation, registry resolution,
  transitive updates or shared cache reuse. No DockPipe store is required.

## Maintaining the SDK library

For the separate operator workflow, use its pinned inputs below and run
`"$PACKAGE_WORKFLOW_BIN" write` with `DOCKPIPE_STEP_CWD` set to the
repository root. The package workflow regenerates the inventory with the
compiled library and checks it byte for byte. Keep signing keys out of the build.

## Running the operator workflow

The workflow pins the Linux x64 SDK from 83c9c3368236cab294a837b439486f6770913646.
Its manifest digest must match the build input and both installed SDK libraries
in `libraries.json`. PipeLang.Json generates the descriptor and reference codecs.
The package tool computes each source digest from the bytes it packs.

Set PACKAGE_REHEARSAL to a fresh absolute directory outside the checkout for
the disposable registry test (the workflow creates it). Set PACKAGE_SDK to that installed prefix, PACKAGE_LINK_SDK and PACKAGE_LINK_SHA256
to the target link SDK and reviewed manifest digest, PACKAGE_LLC to LLVM llc
and PACKAGE_OUTPUT to an absolute executable destination. Set PACKAGE_WORKFLOW_BIN
to the absolute operator path and PACKAGE_WORKFLOW_SHA256 to its independently
verified digest. Use the stack-pinned DockPipe runner with `trusted_executable`
and set `DOCKPIPE_BIN` to its absolute path. Use `--workflow-file workflows/packages/config.yml`.
The workflow exercises signed promotion, resolution, cache relocation and a
native consumer built and run twice offline. It also rehearses R2 publication
for each environment with an offline PipeLang transport double and disposable keys. Use the resulting binary
with the following arguments.

* `pack DIRECTORY NAME@VERSION OWNER SDK_SHA256 EDGES` scans DIRECTORY/src, writes
  library.json and release. EDGES is a comma-separated exact list or a dash.
  Relative ASCII .pipe paths preserve nested directories. Each component must
  pass the identifier check. Empty directories, links, case aliases and file
  and directory collisions are rejected. The limits are 128 bytes per relative
  path, 128 files, 128 directories, 1 MiB per file and 64 KiB per metadata file.
  The runtime evaluation limit
  can reject a smaller inventory. Graph depth is bounded to eight edges.
* `update PROJECT REGISTRY SDK_MANIFEST ORIGIN` explicitly writes pipelang.lock.json.
  Changing an existing locked release requires a new version. A failed update
  leaves the lock intact. Use separate project roots for separate registries.
  PROJECT/pipelang.json binds each approved publisher to a package name. No search or
  cross-registry fallback occurs. PROJECT/REGISTRY.pem is the pinned verification
  key. ORIGIN/current contains the SHA-256 of the active index without LF.
  Initialize PROJECT/REGISTRY.floor with 0 on first trusted bootstrap.
  ORIGIN/indexes/SHA256 starts with `index-v1 REGISTRY SEQUENCE EXPIRY` then concatenated
  release lines. The adjacent .sig signs the exact bytes (OpenSSL dgst -sha256).
  A row contains identity, owner, SDK pin, descriptor pin, edges and ordered
  comma-separated path:size:sha256 triples. A seventh field pins release metadata
  and is required on official channels. Use single spaces and LF.
* `verify PROJECT REGISTRY SDK_MANIFEST ROOT` reconstructs the graph from the lock,
  checks each ROOT/NAME@VERSION and atomically writes PROJECT/references.json.
  Only pass it to --source-libraries after success. Recreate it on relocation.
  Supply a verified installed SDK and link inputs to the compiler separately.

The generated PipeServe.Client descriptor pinned cfbca2dcfd1026a24e7648007e38f3f005ce96463d53a2b2e734d0b8689f4b53.
Two roots admitted the same lock. Changing, adding or moving a source, editing
the descriptor or changing the requested version failed admission.

## Operator cache and offline builds

Use one private cache per trust domain. Never restore executable caches from
untrusted writers. Inside a domain, REGISTRY scopes blobs, sources-v1 and compiled
results. Create CACHE/REGISTRY with mode 0700. Serialize installs and builds by
running the tool under `flock CACHE/REGISTRY/lease`, holding the same lease during
external consumption. This is a caller requirement for the preview.

* `install PROJECT REGISTRY SDK_MANIFEST CACHE ORIGIN` fetches from a mounted
  static tree. Replace ORIGIN with a dash for offline mode. Each object is one
  bounded source file under blobs/SHA256, with no archive expansion or links.
  Recheck every blob and derived file. Publish individual files with atomic writes.
  Only successful admission publishes references. Interrupted work can leave
  reusable blobs and incomplete directories. Existing corrupt files fail closed.
* `build PROJECT REGISTRY SDK_PREFIX CACHE ORIGIN LINK_SDK LLC TARGET ENTRY.pipe MODULE.CLASS.METHOD PROFILE`
  installs, then builds a flat project with a verified toolchain supplied by
  the operator. build.inputs binds source inventory, complete graph, static GNU ABI,
  profile, entry, target, compiler, SDK and link manifests, LLVM and linker.
  build.receipt identifies the verified executable after success. Retain this
  file only for that invocation. No workflow file hashing helper is assumed or
  required. The tool hashes the actual files.
* Scope/limit sets the decimal byte budget (default 64 MiB). Admission checks
  apparent disk use before adding sources and before committing a compiled
  output. Use a filesystem quota for a hard cap including temporary compiler
  files. `evict-blob CACHE/REGISTRY SHA256` takes an exclusive nonblocking lease
  and removes one operator-selected unused blob. Automated LRU across all tiers
  and cleanup of abandoned compiler staging files remain open.

A disposable two-project test of PipeServe.Client on Linux x64 fetched 8,384
bytes in eight cold reads. A warm offline hit took 0.358 s. With only the blobs
copied into a fresh cache and Docker networking disabled, a 0.722 s rebuild
fetched zero bytes and returned 0. Final apparent size was 2,409,034 bytes
(not peak disk). Targeting ARM64 missed the x64 result and failed on the x64
crt1.o. Two concurrent leased installs fetched eight then zero blobs. A 160 ms
timeout interrupted a cold install and retry downloaded six remaining blobs.
An active lease prevented eviction. A 512-byte budget, missing offline blob and
corrupt restore failed. These are local observations for #221, #73 and PNP #23,
not timing guarantees or proof of cooperative cancellation on both targets.

## Running a custom registry

On the registry host, use a new private directory and a separate publisher
public key. The official channel names are reserved. The publisher keeps
the private key and provides the signed project to the operator.

```sh
pipelang package init-registry --registry local --admin /srv/private
pipelang package authorize --registry local --admin /srv/private \
    --name Example --publisher team --public-key /secure/team.pem
pipelang package publish --registry local --admin /srv/private \
    --project-root /incoming/Example --identity Example@1.0.0 \
    --primary /srv/registry --mirror /srv/recovery
```

Distribute only `local.pem` and `local.floor` from the private directory
as client trust inputs. Serve the primary tree read-only. For R2, add
`--bucket YOUR_BUCKET` to the upload command below for a custom registry.
Official registries select their own fixed bucket. No DockPipe install is required.

## Registry ownership and recovery

Use workflows/packages.publish/config.yml only with a disposable PACKAGE_REHEARSAL
directory. Set PIPELANG_CLI to the absolute path to the installed `pipelang` executable.
Set PACKAGE_REGISTRY and PACKAGE_IDENTITY. The workflow
takes a writer lease. PACKAGE_MODE defaults to stage. Publish and withdraw are
explicit lowercase modes. The same layout can be exercised with the PipeLang
rehearse command in workflows/packages/config.yml.

1. The publisher runs `pipelang package sign` in `source/` using their own key. The operator keeps admin/
   outside both origins. Bootstrap admin/head with a single dash. Supply
   NAME.owner (publisher identifier without LF), OWNER.pem, signing.key and
   REGISTRY.pem. Use distinct key pairs. Registry operators independently
   approve these bindings. Never ship the admin directory or fixture keys.
2. Under the lease, verify the authorized publisher, inventory and immutable
   version. Copy identical files to primary and mirror, check both copies and
   verify the signed catalog on each. Each index embeds exact manifest rows.
   The one-hour index expires independently of the immutable objects. Stage
   leaves current alone. Publish advances admin/head and then the two pointers.
   Pointer changes are atomic individually. Retry under the lease after a partial
   failure. Identical publication may renew the sequence and expiration.
3. Update records the largest verified sequence and index hash in REGISTRY.floor.
   Protect this file against deletion or rollback. A fresh client needs a trusted
   minimum from the operator for historical rollback protection. Withdraw removes
   the row from discovery and tombstones the identity while retaining the locked
   objects. Use a new version for corrections. Handle compromise separately under
   [SECURITY](../../SECURITY.md). For rotation, distribute the next key and
   sequence floor through the trusted configuration channel. Verify the previous
   head with its old key before cutting over, re-sign an identical verified head
   under the new key on isolated replacement origins, then publish a new sequence.
   Switch clients and origins together. There is no automatic root-key rollover.
4. To recover, freeze writers and compare the approved mirror with admin/head.
   Restore indexes, signatures, manifests and blobs to another static origin.
   If the restored index has expired, hold the writer lease and republish an
   unchanged active release from its signed source to the replacement trees.
   This signs a fresh generation with a higher sequence and a new one-hour
   expiry. Confirm both current pointers match admin/head. Keep the retained
   client floor throughout recovery.
   Verify update against the retained floor and perform a fresh locked install
   before changing routing. Retain the original trust identity. Never reset the
   floor to make recovery succeed.

## Public registries

| Registry | HTTPS origin | R2 bucket |
| --- | --- | --- |
| pipelang-staging | https://packages-staging.pipelang.dev | pipelang-packages-staging |
| pipelang-production | https://packages.pipelang.dev | pipelang-packages-production |

With `public-https`, these two identities select fixed origins and disable mirror
fallback. A first add provisions the pinned channel key from the installed SDK
and initializes the channel sequence floor. Preserve both files. The Linux
client uses the system CA bundle unless a channel-specific .ca is present.
An incomplete trust pair or a missing floor for a locked graph fails. Never
use the staging signing key, floor or cache for production. A dash still selects
offline restore. Only add and update consult the signed release index.

For other public static HTTPS registries use public-https in place of ORIGIN. Configure the
trusted PROJECT/REGISTRY.public-origin and .public-mirror base URLs without
trailing slashes or LF and a .ca PEM bundle. Only mark wholly public namespaces
this way. The client uses explicit CA roots and disables ambient proxies, redirects
and URL globbing. Only locked blob requests can fail over after a connection
or DNS failure, a TCP connect timeout, or HTTP 502/503/504.
Authorization, TLS, digest and signature errors fail closed. For local rehearsals
only, public-outage selects a preapproved absolute mirror directory. Private
registries use mounted paths with separate caches and no public configuration.

The Linux x64 rehearsal used two loopback TLS origins with disposable certificates.
Stopping the primary forced eight verified mirror reads into a new cache.
Local tests also covered a changed signed version, corrupted source and index,
interrupted staging, two serialized promotions, rollback, withdrawal, a copied
recovery tree and rejection of an old signature after changing the client key.

## R2 publication

DockPipe Cloud owns the buckets, TLS bindings and Terraform state under
`infra/terraform/pipelang-packages`. Its custom domains default to disabled.
Create independent admin, primary and recovery directories per registry.
The local recovery tree is not the other environment.

Under the same exclusive admin lease as promotion, run the following command
after publishing to the local trees. Supply a private service profile via an absolute
path outside the project and registry. The publisher binds its endpoint and
bucket before sending a request. The profile contains `endpoint`, `bucket`, `region`
(`auto` for R2), `authority_file`, `access_key` and `secret_key`. Keep it private to
the invoking user and remove it when the command exits.

```sh
pipelang package upload --admin "$admin" --registry "$registry" --origin "$primary" \
    --account "$account_id" --previous "$previous" --profile "$profile"
```

Use `-` for the first publication only. Otherwise supply the digest in the
last confirmed remote current pointer. Retain its signed local index. The tool
checks the new signed head and increasing sequence, uploads the referenced
blobs, manifests, index and signature with conditional creates, and verifies
the downloaded bytes. It then switches current with no-store and an ETag
condition. See [R2 conditional writes](https://developers.cloudflare.com/r2/api/s3/api/).
If a request fails, compare remote current with the local head before retrying.
A lost response can follow a committed write. Never force a pointer overwrite.
After withdrawal, retain previously uploaded immutable objects for locked restores.

The offline test double cannot qualify live credentials, DNS, certificates or
R2 behavior. GitHub Releases mirroring and the PNP #19 and PipeServe #34
consumer receipts remain separate work.

## Offline SDK bootstrap and distribution

Each platform installer builds the client from this checkout and the SDK it just
installed. The installer binds its imports to the intermediate manifest. CMake
then seals the final manifest including the executable. No registry, package
cache, prior SDK or DockPipe binary participates in installation.

Run `"$DOCKPIPE_BIN" --workflow-file workflows/packages/independent.yml` on Linux x64 with
Docker and Git to check the committed tree. It prepares an Ubuntu toolchain,
builds with networking disabled, verifies the manifest after relocation and
tests a consumer. Only after that succeeds does it acquire the pinned OpenSSL
source for the test peer. The second container uses loopback only.

The installed client runs `/usr/bin/curl` with an empty environment, an explicit
CA bundle, a 15-second deadline and a 1 MiB output limit. R2 publication uses
curl SigV4 and requires writable private scratch space under `/dev/shm`. The
publisher removes its request snapshot and temporary credential file after
the transfer, including cooperative cancellation. A hard kill can leave this
private directory until cleanup or reboot. Ordinary restores never create it.

### Local registry verification

Use the relocated SDK test in `workflows/release/assets/scripts/test-installed-packages.sh`
to create a disposable custom registry. Compile
`workflows/packages/assets/peer` with `Peer.pipe` and entry `RegistryTests.Peer.Run`
using the installed SDK and the test TLS provider as shown in `test-network.sh`.
Run the following test in a Linux container with networking disabled, no service
credentials, and only the loopback interface. Map
`00000000000000000000000000000000.r2.cloudflarestorage.com` to `127.0.0.1`
in the container and allow the unprivileged peer to bind port 443.

```sh
PACKAGE_TEST_CLI="$relocated/bin/pipelang" PACKAGE_TEST_PEER="$peer" \
    PACKAGE_TEST_PROJECT="$disposable_test_root" DOCKPIPE_STEP_CWD="$PWD" "$PACKAGE_WORKFLOW_BIN" network
```

The peer accepts disposable requests for one fixture bucket. The test exercises
conditional object creation, generation checks, full readback, identical retry recovery, stale write rejection,
signed HTTPS installation, mirror restrictions and warm offline recovery.

## Locked PipeView components

Package inventories can contain nested .pview, .pxml and .pstyle declarations alongside .pipe
sources. All use the same path, digest, signature and offline cache checks.
A view import uses the exact library name and a descriptor-relative source
path, for example `use Kit from "PipeKit.Controls/Forms/Controls.pview";`.
The compiler looks up that key in the verified inventory. It never follows
an import as a filesystem path.

Use `pipelang bindings --project-root DIR --entry Settings.pipe` with the
SDK, view, output and cache arguments shown in the
[installed settings example](../../examples/pipeview-settings). The typed
model must be self-contained in that entry under src. This mode restores
package assets for the view. It does not link other model modules into the
entry. The HTML server separately imports the installed PipeLang modules
when building the application.

## Installed desktop client

Run `pipelang package capabilities` on the execution host. Decode the result
using `PackageCapabilitiesJsonCodec.DecodeOwned` from the matching installed
`PipeLang.Packages` library. The report includes the host target, actual SDK
manifest hash, local tool availability and reasons for unavailable operations.
The HTTPS probe checks the executable. A transfer still requires a trusted
CA bundle and a verified server. Catalog signatures and publisher bindings
are checked separately. An offline install requires a reviewed lock and a
complete cache.

Linux uses its existing system utilities. macOS uses the SDK platform archive,
`/usr/bin/openssl`, `/usr/bin/curl` and `/etc/ssl/cert.pem`. Windows uses the
SDK archive and system curl. Select a trusted OpenSSL executable using an
absolute `PIPELANG_PACKAGE_OPENSSL` and set `PIPELANG_PACKAGE_CA` to a PEM
bundle for official downloads that lack a project CA. Custom origins use
their own `REGISTRY.ca`. No PATH search selects either tool. Windows defaults
to `%LOCALAPPDATA%/pipelang/packages`. Set `--cache` to select a private
directory. The project and cache leases remain held through compilation.

Desktop clients also support explicit local overrides for install and managed builds.
Desktop operator commands require the same explicit OpenSSL selection. Upload
also requires curl with SigV4 support. The offline tests use an invalid profile
to verify that the client refuses a destination mismatch before network I/O.
The release workflow runs a signed local registry and a typed external
consumer on the relocated SDK. The Linux independence workflow additionally
runs the HTTPS and publication fixtures. Neither workflow publishes an SDK.
