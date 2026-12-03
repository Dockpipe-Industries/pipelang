# Toolchain SHA-256

The Mbed TLS Contributors maintain TF-PSA-Crypto. PipeLang's native toolchain
owners maintain the SHA-256 integration and update the pin. See
[PROVENANCE.json](PROVENANCE.json) for the official release asset and archive
checksum. The installed SDK includes that record and the upstream license.

The containment bootstrap, SDK tools and standalone C++ emitter all build the
same portable SHA-256 driver from these vendored sources. CMake verifies the
source checksums before compiling. The build uses the host C/C++ toolchain
already selected for Linux x64/ARM64 and macOS Intel/ARM64. The Windows workflow
selects the C driver from the same checksum-pinned LLVM-MinGW archive as the C++
driver. Once the existing build tools are available, configuring and building
the hash target requires no network access, extra crypto packages, code
generation, or language toolchain. The integration selects only SHA-256.

When upgrading, take the latest security release on the maintained 1.1 LTS
branch and verify the upstream archive checksum. Replace the files listed in
SHA256SUMS with their upstream versions and review the configured C and C++
include dependencies for each host. Regenerate SHA256SUMS in path order and
update its pin in the hash target together with the provenance record. The
wrapper uses the private driver interface. Recheck the signatures, return
codes and context lifetime on each upgrade. Run the known-answer and package
tests, compare generated symbols and deterministic archives, and repeat the
source bootstrap and installed SDK checks on the supported hosts.
