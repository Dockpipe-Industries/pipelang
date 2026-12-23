#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh
source workflows/tls.stream/assets/scripts/openssl-headers.sh

proof=$1
target=$2
provider=$3
binding_tools "$target"
case "$target" in
    macos-arm64)
        configuration=darwin64-arm64-cc
        triple=aarch64-apple-darwin
        ;;
    macos-x64)
        configuration=darwin64-x86_64-cc
        triple=x86_64-apple-darwin
        ;;
    windows-arm64)
        configuration=mingw64
        triple=aarch64-pc-windows-gnullvm
        ;;
    windows-x64)
        configuration=mingw64
        triple=x86_64-pc-windows-gnullvm
        ;;
    *) exit 2 ;;
esac

unavailable() {
    printf 'Cannot qualify %s/%s: %s\n' "$target" "$provider" "$1" >&2
    exit 2
}

if [[ "$target" == windows-* ]]; then
    bin=$(dirname "$cxx")
    architecture=${triple%%-*}
    export PATH="$bin:$PATH"
    export CC="$architecture-w64-mingw32-clang.exe"
    export AR=llvm-ar.exe RANLIB=llvm-ranlib.exe
    export CARGO_TARGET_AARCH64_PC_WINDOWS_GNULLVM_LINKER="$CC"
    export CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_LINKER="$CC"
else
    export CC=/usr/bin/clang AR=/usr/bin/ar RANLIB=/usr/bin/ranlib
fi

if [[ "$provider" == openssl ]]; then
    make_tool=${PIPELANG_TLS_MAKE:-}
    [[ -x "$make_tool" ]] || unavailable 'GNU make is required by OpenSSL Configure'
    command -v perl >/dev/null || unavailable 'Perl is required by OpenSSL Configure'
    if [[ "$target" == windows-* ]]; then
        # Native make converts an absolute MSYS path to a drive-letter path.
        # MSYS Perl would then split that path at the colon. Both Configure
        # and the make recipes run from the verified source directory.
        export PERL5LIB=../perl/lib
    fi
    (
        cd "$proof/source"
        # The selected compiler owns the target. Avoid architecture-specific
        # assembly and x86 switches on Windows ARM64.
        if [[ "$target" == windows-arm64 ]]; then
            export CFLAGS=-O2
        fi
        perl ./Configure "$configuration" no-asm no-shared no-pinshared no-dso no-sock no-quic \
            no-engine no-tests "--prefix=$proof/openssl" --libdir=lib
        "$make_tool" -j1 build_libs
        "$make_tool" -j1 install_dev
    )
    openssl_headers "$proof/openssl/include" > "$proof/openssl-headers.sha256"
    sha256sum "$proof/openssl/lib/libssl.a" "$proof/openssl/lib/libcrypto.a" > "$proof/openssl.sha256"
    exit 0
fi

rustup_tool=${PIPELANG_TLS_RUSTUP:-}
[[ -x "$rustup_tool" ]] || unavailable 'Rust 1.95.0 and rustup are required for the locked source build'
cargo=$("$rustup_tool" which --toolchain 1.95.0 cargo | tr -d '\r') || unavailable 'Cargo 1.95.0 is not installed'
rustc=$("$rustup_tool" which --toolchain 1.95.0 rustc | tr -d '\r') || unavailable 'Rust 1.95.0 is not installed'
if [[ "$target" == windows-* ]]; then
    cargo=$(cygpath -u "$cargo")
    rustc=$(cygpath -u "$rustc")
fi
[[ $("$cargo" --version) == "cargo 1.95.0 "* && $("$rustc" --version) == "rustc 1.95.0 "* ]] ||
    unavailable 'the selected Cargo or Rust compiler has the wrong version'
"$rustup_tool" target list --installed --toolchain 1.95.0 | tr -d '\r' | grep -Fxq "$triple" ||
    unavailable "Rust standard library for $triple is not installed"
cp -R modules/crypto "$proof/crypto-source"
printf '%s  %s\n' \
    92ada0ac85b0ba00736211c2cbfec6599d426d4f05a396f1ec2597e26dbaa3df "$proof/source/Cargo.lock" \
    537415a296be488edf2a780f1eb05d22dc7b76535b5dcefff231b7b65b63f3e8 "$proof/crypto-source/Cargo.lock" \
    > "$proof/locks.sha256"
sha256sum --check "$proof/locks.sha256"
export RUSTC="$rustc" CARGO_HOME="$proof/cargo" CARGO_TARGET_DIR="$proof/target"
export AWS_LC_SYS_STATIC=1 AWS_LC_SYS_USE_SYSTEM=0 AWS_LC_SYS_CMAKE_BUILDER=0 SOURCE_DATE_EPOCH=0
rustls=(--manifest-path "$proof/source/Cargo.toml" --target "$triple")
crypto=(--manifest-path "$proof/crypto-source/Cargo.toml" --target "$triple")
# Build scripts and procedural macros run on the compiler host, which on
# Windows uses MSVC even when the library target uses LLVM-MinGW.
host_triple=$("$rustc" -vV | tr -d '\r' | sed -n 's/^host: //p')
expected_host=$triple
if [[ "$target" == windows-* ]]; then
    expected_host="${architecture}-pc-windows-msvc"
fi
[[ "$host_triple" == "$expected_host" ]] || unavailable "expected native Rust host $expected_host, got $host_triple"
fetch_options=(--locked)
if [[ "$host_triple" != "$triple" ]]; then
    fetch_options+=(--target "$host_triple")
fi
"$cargo" fetch "${fetch_options[@]}" "${rustls[@]}"
"$cargo" fetch "${fetch_options[@]}" "${crypto[@]}"
export CARGO_NET_OFFLINE=true
options=(--release --frozen --offline --jobs 1 --verbose)
"$cargo" build "${rustls[@]}" "${options[@]}" --package rustls-ffi \
    --no-default-features --features aws-lc-rs,prefer-post-quantum
"$cargo" build "${crypto[@]}" "${options[@]}"
sha256sum --check "$proof/locks.sha256"
mkdir -p "$proof"/{rustls,crypto}/{include,lib}
cp "$proof/source/librustls/src/rustls.h" "$proof/rustls/include/"
cp "$proof/source/Cargo.lock" "$proof/rustls/"
cp "$proof/target/$triple/release/librustls_ffi.a" "$proof/rustls/lib/"
cp "$proof/crypto-source/include/"pipelang_crypto{,_stream}.h "$proof/crypto/include/"
cp "$proof/crypto-source/Cargo.lock" "$proof/crypto/"
cp "$proof/target/$triple/release/libpipelang_crypto.a" "$proof/crypto/lib/"
(
    cd "$proof/rustls"
    sha256sum include/rustls.h lib/librustls_ffi.a Cargo.lock > SHA256SUMS
)
(
    cd "$proof/crypto"
    sha256sum include/pipelang_crypto.h include/pipelang_crypto_stream.h lib/libpipelang_crypto.a Cargo.lock > SHA256SUMS
)
