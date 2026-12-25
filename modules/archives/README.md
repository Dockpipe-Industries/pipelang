# PipeLang.Archives 0.2.0

The optional [source library](library/library.json) depends on PipeLang.Native.
Supply a private staging directory and fresh output paths. The caller owns
the input allowlist, trusted file hashes and promotion after success. Discard
staging on failure or cancellation. A partial file may remain there.

## TAR.GZ

Pass ordered TarFile records to TarGzip.Write. Each record supplies the UTF-8
archive name, physical source path, size and Unix permission mode (0644 or
0755). The limit is 4,096 files totaling 512 MiB of payload. The writer rejects
duplicates, unsafe paths and nonregular sources. It emits regular members,
PAX extended paths as needed, zero ownership and timestamps, 512-byte member
alignment and 10 KiB record blocking. The gzip envelope uses level 9, mtime
zero and OS 255. TarGzip.Verify compares the decompressed stream with the
expected headers, contents and padding, including end records.

## ZIP

SingleZip.Write and SingleZip.Verify take a ZipFile and an archive path.
They handle a single nonempty flat ASCII regular file up to 512 MiB, classic
ZIP with raw level-6 DEFLATE, Unix attributes and the DOS epoch. The first
pass measures the compressed length and CRC-32. The second writes both
headers without seeking or a data descriptor. Readback compares the entire
payload to its source and checks CRC, local header, central directory,
offsets and end record. Unsupported layouts fail closed.

Both writers verify before returning success. Verification streams bounded
data and never extracts a path from the archive. ArchiveIO.Check separately
checks a single gzip stream with an exact expanded length. Zero accepts a
complete member with no payload. An empty file, a truncated trailer and
trailing bytes all fail. These checks do not authenticate the sender.

The [gzip regression](../../workflows/native.debug/assets/archive-gzip/src/Entry.pipe)
uses the archive and native libraries with the providers below. Run
`NativeProof.ArchiveGzip.App.Run` with one fresh absolute directory and the
archive tooling budget of `PIPELANG_APPLICATION_STEPS=33554432`. Expect a
result of zero.

## Installed qualification

The release workflow uses the zlib source archive from `zlib.lock.json`.
For offline runs set `PIPELANG_ZLIB_ARCHIVE` to the matching local file.
Hosted package jobs verify the pin before extraction. The separate hosted
ARM Mac job supplies this input when the self-hosted job runs offline.

Each host compares complete ZIP and TAR.GZ digests with the same fixture
and extracts both with CMake for independent readback. The TAR.GZ member
uses a UTF-8 name. The flat ZIP profile requires ASCII and checks that
unsupported names fail. Invalid paths, truncation and expansion limits
are tested separately. Mid-stream cancellation still needs qualification.

## Native providers

Compile the C++20 adapters under native-binding against the installed v1
dependency headers. Link zlib from [the source pin](zlib.lock.json) using
adler32, crc32, deflate, trees, zutil, inflate, inftrees and inffast. Preserve
the upstream license. The gzip adapter handles deterministic gzip and bounded
integrity checks. For verification, `gzip_open` takes the UTF-8 selector
`verify` and a nonnegative expanded length in the scalar. Empty selector
bytes preserve the original compression call (zero) and legacy verification
calls (positive lengths). The codec adapter exposes incremental raw compression,
gzip/raw inflation, byte consumption and CRC-32. Compression handles are
invocation-owned and retired on close. PipeLang owns the container formats.

The file-stream provider supplies read_range, create_output, write_output and
finish_output. An optional positive create_output scalar reserves the initial
logical file length on an exclusive new handle. Zero keeps the normal empty
file behavior. The platform provider supplies physical_stat, physical_files
and physical_member. By default, physical_files rejects links. Scalar 1
admits only regular-file aliases resolving beneath the root. physical_member
returns the resolved path and whether any execute bit is set.

Bind the complete export list and archive digests in the target-specific
native dependency manifest. Keep earlier descriptor and provider pins intact
when using a previously qualified version.
