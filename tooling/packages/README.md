# Standalone source packages (experimental)

This standalone application is authored in PipeLang per #219. It consumes the
installed SDK and leaves the native compiler, CLI and SDK contracts unchanged.

Jamie reviewed the #219–222 contract and evidence plan in chat on 2026-12-12.
This Linux x64 experiment uses the published PipeLang.Processes library (unsupported
on ARM64) and trusted GNU tools and OpenSSL under /usr/bin. Use a private workspace
with absolute normalized ASCII paths, no symlinks, and a single writer per project.
Keep the trusted project configuration, public key and reviewed lock under version
control. The lock is an authority on subsequent installs. Review its diff like code.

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

## Running the experiment

Set PACKAGE_REHEARSAL to a fresh absolute directory outside the checkout for
the disposable registry test (the workflow creates it). Set PACKAGE_SDK to that installed prefix, PACKAGE_LINK_SDK and PACKAGE_LINK_SHA256
to the target link SDK and reviewed manifest digest, PACKAGE_LLC to LLVM llc
and PACKAGE_OUTPUT to an absolute executable destination. Run the pinned DockPipe
0.6.33 with DOCKPIPE_BIN absolute and --workflow-file workflows/packages/config.yml.
The workflow builds the tool and runs its graph tests. Use the resulting binary
with the following arguments.

* `pack DIRECTORY NAME@VERSION OWNER SDK_SHA256 EDGES` scans DIRECTORY/src, writes
  library.json and release. EDGES is a comma-separated exact list or a dash.
  Only flat ASCII .pipe filenames are supported. The ceiling is 128 files,
  1 MiB per file and 64 KiB per metadata file. The runtime evaluation limit
  can reject a smaller inventory. Graph depth is bounded to eight edges.
* `update PROJECT REGISTRY SDK_MANIFEST ORIGIN` explicitly writes packages.lock.
  PROJECT/packages begins with `REGISTRY SDK_SHA256 ROOTS` then one
  `NAME OWNER` per line. Each name binds to this one registry. No search or
  cross-registry fallback occurs. PROJECT/REGISTRY.pem is the pinned verification
  key. ORIGIN/current contains the SHA-256 of the active index without LF.
  Initialize PROJECT/REGISTRY.floor with 0 on first trusted bootstrap.
  ORIGIN/indexes/SHA256 starts with `index-v1 REGISTRY SEQUENCE EXPIRY` then concatenated
  release lines. The adjacent .sig signs the exact bytes (OpenSSL dgst -sha256).
  A row contains identity, owner, SDK pin, descriptor pin, edges and ordered
  comma-separated path:size:sha256 triples. Use single spaces and LF.
* `verify PROJECT REGISTRY SDK_MANIFEST ROOT` reconstructs the graph from the lock,
  checks each ROOT/NAME@VERSION and atomically writes PROJECT/references.json.
  Only pass it to --source-libraries after success. Recreate it on relocation.
  Supply a verified installed SDK and link inputs to the compiler separately.

The generated PipeServe.Client descriptor pinned cfbca2dcfd1026a24e7648007e38f3f005ce96463d53a2b2e734d0b8689f4b53.
Two roots admitted the same lock. Changing, adding or moving a source, editing
the descriptor or changing the requested version failed admission.

## Cache and offline builds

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

## Registry ownership and recovery

Use workflows/packages.publish/config.yml only with a disposable PACKAGE_REHEARSAL
directory. Set PACKAGE_OUTPUT, PACKAGE_REGISTRY and PACKAGE_IDENTITY. The workflow
takes a writer lease. PACKAGE_MODE defaults to stage. Publish and withdraw are
explicit lowercase modes. The same layout can be exercised with the PipeLang
rehearse command in workflows/packages/config.yml.

1. The SDK owner runs pack under source/ and signs source/release to release.sig
   using OpenSSL dgst -sha256 and their own key. The operator keeps admin/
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

For public static HTTPS use public-https in place of ORIGIN. Configure the
trusted PROJECT/REGISTRY.public-origin and .public-mirror base URLs without
trailing slashes or LF and a .ca PEM bundle. Only mark wholly public namespaces
this way. The curl transport disables user configuration, proxies, redirects
and URL globbing. Only locked blob requests can fail over after a connection
or DNS failure, a timeout without HTTP response, or HTTP 502/503/504.
Authorization, TLS, digest and signature errors fail closed. For local rehearsals
only, public-outage selects a preapproved absolute mirror directory. Private
registries use mounted paths with separate caches and no public configuration.

The Linux x64 rehearsal used two loopback TLS origins with disposable certificates.
Stopping the primary forced eight verified mirror reads into a new cache.
Local tests also covered a changed signed version, corrupted source and index,
interrupted staging, two serialized promotions, rollback, withdrawal, a copied
recovery tree and rejection of an old signature after changing the client key.

The Terraform draft under registry/terraform separates private staging and
release storage. The public hostname is opt-in. Before any provisioning, review
DNS, TLS, scoped release identity, retention, rollback history, limits, billing
alerts and recovery ownership with Jamie. Pin the independent public GitHub
destination and test byte parity through the actual hosting adapters separately.
No live R2 or GitHub Releases upload is implemented by the rehearsal. Transfer
registry administration to pipelang-packages when available. PNP #19 and
PipeServe #34 still own their full SDK consumer receipts. Keep the #14 pilot
out of the PipeServe SDK dependency graph.
