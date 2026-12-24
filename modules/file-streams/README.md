# PipeLang file streams

The package ships the PipeLang.IO source descriptor and a C++ adapter for the
generated interface. Select one installed provider at configuration.

- For SDKs containing #340, set `PIPELANG_FILE_STREAMS_SDK_CRYPTO=ON` and
  supply `PIPELANG_CORE_MANIFEST_SHA256`. The package verifies the SDK,
  target, receipt and native archive. Its adapter uses the dependency v1
  SHA-256 operations and keeps provider tickets private.
- For the optional Linux CryptoStream provider, pin both the core and
  `PIPELANG_CRYPTO_STREAM_MANIFEST_SHA256` and supply both installed prefixes.

Consumers must also pin `PIPELANG_FILE_STREAMS_MANIFEST_SHA256` after installation.
The provider choice is fixed in the package. There is no runtime fallback.
Capture and digest use held POSIX descriptors on Linux and macOS and relative
handles on Windows. Use `C:/directory` syntax and forward slashes on Windows.
Named streams, reparse points, trailing dots or spaces and embedded backslashes
are rejected. Append uses native append access on both runner families.
`ExclusiveOutputAdapter` requires the separate Linux CryptoStream package
for its live writer digests. The SDK crypto profile supports capture and
digest through `FileAdapter` and rejects the exclusive output header.

Composition admits an absolute directory as a held directory-object
capability. Callers select canonical relative paths and a bounded native
path profile. Capture and digest accept regular files and refuse symlinks.
Hardlinks are permitted, and the returned link count is a metadata
observation. The provider retains the root and ancestor descriptors and
compares the named edges and final file revisions at its observation points.
The captured buffer is an immutable copy of the bytes the adapter accepted.
Use a controlled local workspace. Concurrent mutations that escape metadata
observations can still affect the accepted bytes. The API offers neither a continuous namespace observation nor an atomic
snapshot of a concurrently modified source. Reads can precede a late refusal.

Source owns the lifetimes of successful captures and uses CloseSnapshot.
Repeated close works while the local tombstone remains. Closed or foreign
IDs cannot read or refer to another capture. Digest streams through CryptoStream
in blocks of at most 64 KiB. Capture admits at most 4 MiB per file. Digest
admits at most 512 MiB. The adapter probes EOF at the cap before accepting the
result. Each operation charges openat, fstatat, fstat and read attempts,
including retries, to the selected finite syscall budget. Root admission uses
its own budget. Local kernel calls may stall between cancellation checks.

One executable link domain has eight owners, eight concurrent operations,
256 held or reserved descriptors and eight pending or retained snapshots with
32 MiB of reserved capture payload. Returned ByteBuffer copies and allocator
overhead have separate costs. Calls on a busy owner fail immediately. An owner
must outlive its calls. Cancellation releases in-flight native resources and
publishes no captured buffer. Read failures carry NoDurableOutput because the
read operations create no named output.

ExclusiveFileOutput provides direct exclusive creation and bounded appends to
its new descriptor. It never replaces or deletes an existing
name. It defaults to 4 MiB total and accepts the runtime's 1 MiB bounded
fragments. A composition can explicitly select up to 32 MiB for a controlled
staged writer. The writer and reader share the existing native owner, operation,
and descriptor ledgers.

Successful creation returns a live handle and makes the name visible.
Append, commit and close update or retire that handle. Append failure or
cancellation consumes an admitted writer and retains any named effect.
Close of an unfinished writer returns Unknown even when releasing its native
resources succeeds. A recent closed handle replays its typed terminal effect.
Commit checks the written length, syncs the file and parent directory, seals the
digest, verifies the observed name and root, and closes native resources.
Committed describes the checks at that point. The controlled workspace must
exclude concurrent external writers for an independently stable output.
AtomicFileReplacement holds both the target directory and its private
staging directory. A caller first commits a staged file, then supplies that
file's observed identity and extent. A single rename replaces the target and
the adapter checks the visible file identity. POSIX syncs both directories.
Windows renames the held source relative to the destination directory, then
flushes the file handle. Crash durability of directory metadata on Windows
remains unqualified. Failure or
cancellation after the rename attempt carries Unknown, so the caller can read
back the target before deciding how to reconcile it.

The staging directory is reserved for its composition owner. The euid and
mode checks enforce private OS access, while cooperation is required among
processes running as that same user. Metadata checks report observed changes.
The contract does not furnish a continuously immutable staging namespace.
ExistingFileAppend admits a caller-selected extent cap up to 8 GiB and
appends one bounded fragment to an existing private regular file. Inspection
returns the observed extent and revision, and each append requires that pin.
One O_APPEND write on POSIX or FILE_APPEND_DATA write on Windows places
the bytes at the current end. Windows requires a user-owned single-link
file with a private ACL, then reopens it to observe the final timestamp. A short
write or cancellation after the attempt returns Unknown with retained effects.
The adapter does not retry a partial fragment. Stale pins refuse further
writes, so a caller can inspect and reconcile the current stream first.
Success describes the visible extent after the descriptor closes. It does
not promise a per-record disk sync.

Configure the package with exact core and CryptoStream manifest pins and an
independent absolute installation prefix. Select that prefix and its exact
manifest when building a consumer, and supply the installed Source descriptors
to the compiler. No downloads occur during dependency selection.
The qualification consumer in tests/file-streams compiles and runs the same
Source cases against normal, instrumented and relocated SDKs. Sanitizer
instrumentation covers the C++ consumer, generated Source and native adapter.
The installed Rust provider is used as built.
