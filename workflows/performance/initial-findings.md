# Initial Linux x86-64 performance investigation

These measurements use an Intel Core i9-10900K. They are a host baseline for
the performance work in #197. The hosted ARM64, macOS, and Windows runs each
need their own baseline.

## Semantic analysis

The source-project linker used to copy the accumulated set of visible values
for nested statement lists even when those lists were empty. Elide those
copies and keep the branch-local variable rules for the scopes that exist.

The benchmark alternated pre-change and candidate compilers, using one
unreported warm-up and five measured samples per condition. These are
standalone analysis requests in fresh processes. Timings include JSON
transport and semantic output.

| Locals | Pre-change median | Candidate median |
| --- | ---: | ---: |
| 256 chained | 14.28 ms | 10.06 ms |
| 512 chained | 36.21 ms | 17.31 ms |
| 1,000 chained | 113.44 ms | 32.20 ms |
| 1,000 independent | 113.50 ms | 30.88 ms |

All compared responses matched byte for byte, including scope and diagnostic
fixtures. Both compiler variants passed the existing compiler-intelligence
assertions. The 1,000-local chained response remained 454,083 bytes, and
observed peak process RSS was approximately 11 MiB on both builds.

With the reachable declaration count held constant, distributing 32 records
over one to 32 imports changed the baseline median from 3.68 ms to 4.06 ms.
At a fixed call count, increasing the number of closed generic
instantiations from one to 32 increased the response from 114,258 to
186,972 bytes and changed the median from 8.03 ms to 11.05 ms. These controls
help isolate the local-scope issue from import count and specialization.

## Fixed executable cost

A separate installed SDK control produced a 4,016-byte object in about
27 ms and linked the same program into a 4,107,368-byte executable in
about 485 ms total. The GNU linker invocation accounted for about 212 ms
and each of the two link SDK verification passes took about 116 ms.
The control used the December 8 installed Linux SDK and a staged static
link SDK. The timed executable returned the independently computed answers.

The existing timing checks use different deadlines across platforms. The
compiler-intelligence oracle ran below 134 ms in this Linux control.
Its original three-second POSIX unit limit includes launcher and tracing overhead
and is shared by Linux ARM64 and macOS. Windows uses two seconds. The
cross-platform trace and runtime fixture receipts are needed before
retuning the shared limit. The compiler benchmark can report the gain
directly without using that timeout as a speed threshold.

## Bounded parallel link SDK verification

Native executable builds can hash one previous SDK file while the caller
reads the next. Both the initial admission and the post-link verification
still check the complete pinned inventory. Normal SDK manifest generation
and verification retain their serial behavior.

In six alternating Linux x86-64 trials, minimal application builds improved
from 494.78 to 431.60 ms and multi-file builds improved from 506.83 to
430.04 ms. Their executables were byte-identical across the two builds.
Median peak memory remained close to 69 MiB. Baseline and candidate both
rejected stale manifest hashes, same-size link archive changes made before
the build, and archive changes made during linking. The failure cases
preserved the previously published executable.

An ELF section garbage-collection experiment saved 648,128 bytes on both
measured programs. Link time remained within run-to-run variance. The
candidate keeps the existing link flags pending representative debug and
dependency coverage.

The focused builds finish in well under the existing process deadlines.
Deadline changes for the shared native test workflow need timings from
its representative fixture and platform runs.

Before narrowing the Linux x86-64 compiler-intelligence deadline, we
repeated the same traced unit six times for each compiler under the proposed
two-second limit. Before-change runs took 182.0–189.7 ms, and candidate runs
took 167.8–173.3 ms. All runs completed. Linux x86-64 now uses two seconds for
that unit. ARM64 and macOS retain their prior limits pending matched receipts.
Windows already uses two seconds.

## Go and the other reference toolchains

A separate contained comparison used the December 8 PipeLang SDK, Go
1.22.12, Rust 1.95 and GCC 11.4. The multi-file release fixture used the
same input and output assertions for each language. Values are medians
of three measured samples after a warm-up.

| Toolchain | Fresh app with prebuilt or warm dependencies | After a one-file edit | Executable size |
| --- | ---: | ---: | ---: |
| Go | 93.7 ms | 93.4 ms | 1,237,144 bytes |
| PipeLang | 514.1 ms | 495.1 ms | 4,107,776 bytes |
| Rust | 112.5 ms | 98.8 ms | 5,479,840 bytes |
| C++ | 94.6 ms | 101.3 ms | 900,360 bytes |

Go with an empty build cache took 3,628 ms. Its no-op build retained its
cache and took 42.0 ms. The PipeLang executable above uses its native
release line-table policy, the Rust executable includes line tables, the
Go executable is stripped, and the C++ executable carries no debug info.
Compare size trends under each fixed profile.

As a larger source reference, a separate build of the DockPipe qualification
catalog at revision `c7febba3b287759939281e7d858e29cbedac040e` took 426.5 ms
median (389.9–453.2 ms). The three hosted release-object samples and the
warm-up emitted the same 128,512-byte object with the expected exported
symbol. The catalog measurement stops at object emission.

## ELF executable footprint

The Linux application runtime now compiles functions and data into separate
sections. ELF links discard unreferenced sections and retain the symbol table
and source debug information. The Linux x86-64 comparison used the current
object compiler, the same fixtures, LLVM code generation, and GNU ld. Each
entry is the median of three successful runs.

| Release fixture | Previous executable | Sectioned runtime and linker GC | Previous build | Updated build |
| --- | ---: | ---: | ---: | ---: |
| Small | 4,107,856 bytes | 2,439,648 bytes | 412 ms | 435 ms |
| Multi-file | 4,108,048 bytes | 2,440,040 bytes | 416 ms | 447 ms |
| 1,000 chained locals | 4,245,400 bytes | 2,581,288 bytes | 1,227 ms | 1,214 ms |

The multi-file executable is 40.6% smaller. Linker GC alone produced a
3,464,016-byte executable. The runtime archive grew from 5,059,802 to
5,740,554 bytes. Compressing just that archive with gzip level 6 changed it
from 1,086,132 to 1,156,104 bytes. These values exclude other SDK files.

The small and multi-file debug builds retained their source-line output.
The existing source-trace and installed native-binding checks passed, including
async stack traces, ABI markers in an independently sectioned provider, and
last-good executable preservation on failure. The extra 1,000-local debug
experiment reached the existing 30-second code generation limit on the stock
toolchain. The measured size change does not shorten the runtime test
deadlines, and the small build medians grew under GNU ld.

## Faster Linux linkers and Go

A separate same-machine comparison alternated one warm-up and nine measured
builds per combination. Before the ELF size change, LLVM lld 22.1.8 with two
threads reduced the multi-file executable build from 418 ms with GNU ld to
252 ms. Go built the same workload in 88 ms with its dependencies already
cached. On the small fixture, PipeLang with lld spent 155 ms verifying the
link SDK, 34 ms emitting the object and 44 ms linking. The existing `--linker`
option allows an explicit lld selection. The comparison retained the pinned
SDK verification and source debug information.

Configured CMake/Ninja no-op builds took 9 ms for the small fixture and 15 ms
for multi-file. The corresponding Go no-op builds were 39 ms for both. These
incremental timings use the CMake build graph and the Go cache respectively.
