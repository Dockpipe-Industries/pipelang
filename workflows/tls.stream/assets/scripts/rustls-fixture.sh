#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# CI-only upstream inputs. Installed consumers supply their own pinned prefixes.
set -euo pipefail

sdk=${PIPELANG_TLS_SDK_PREFIX:?}
runner="$sdk/bin/pipelang-contained"
proof=${PIPELANG_TLS_PROVIDER_PROOF:?}
source_archive="$proof/rustls-ffi.tar.gz"
source_pin=db881d08ccfd7fde80717bc752c50b9bafb2a06ed80c7c9640d6a236aaf69819
case "$(uname -sm)" in
    "Linux x86_64") triple=x86_64-unknown-linux-gnu ;;
    "Linux aarch64") triple=aarch64-unknown-linux-gnu ;;
    *) exit 2 ;;
esac
[[ "$proof" == /* && "$proof/" != "$PWD/"* ]]
printf '%s  %s\n' "${PIPELANG_TLS_RUNNER_SHA256:?}" "$runner" | sha256sum --check --status

if [[ ${1:-} != --inside ]]; then
    mkdir "$proof"
    curl --fail --silent --show-error --location --retry 3 --max-time 90 \
        https://api.github.com/repos/rustls/rustls-ffi/tarball/v0.15.7 --output "$source_archive"
    if command -v rustup >/dev/null; then
        cargo=$(rustup which --toolchain 1.95.0 cargo)
        rustc=$(rustup which --toolchain 1.95.0 rustc)
    else
        cargo=/usr/bin/cargo
        rustc=/usr/bin/rustc
    fi
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 600 -- \
        /usr/bin/env PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_PROVIDER_PROOF="$proof" \
        PIPELANG_TLS_RUNNER_SHA256="$PIPELANG_TLS_RUNNER_SHA256" \
        /bin/bash "$0" --inside "$cargo" "$rustc"
fi

: "${CONTAINED_JOB_SLICE:?Native containment is required}"
cargo=$2
rustc=$3
mkdir "$proof/units" "$proof/source" "$proof/cache"
unit() {
    local name=$1
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 300 -- "$@"
}

source workflows/tls.stream/assets/scripts/provider-unit.sh
[[ $("$cargo" --version) == "cargo 1.95.0 "* ]]
[[ $("$rustc" --version) == "rustc 1.95.0 "* ]]
"$cargo" --version
"$rustc" --version
sha256sum "$cargo" "$rustc" /usr/bin/{cc,c++,ar} > "$proof/tools.sha256"
printf '%s  %s\n' "$source_pin" "$source_archive" | sha256sum --check
unit extract /usr/bin/tar -xf "$source_archive" --strip-components=1 -C "$proof/source"
cp -R modules/crypto "$proof/crypto-source"
printf '%s  %s\n' \
    92ada0ac85b0ba00736211c2cbfec6599d426d4f05a396f1ec2597e26dbaa3df "$proof/source/Cargo.lock" \
    537415a296be488edf2a780f1eb05d22dc7b76535b5dcefff231b7b65b63f3e8 "$proof/crypto-source/Cargo.lock" \
    > "$proof/locks.sha256"
sha256sum --check "$proof/locks.sha256"

# Cargo runs offline after the two locked fetches. Use the native cc builder
# for AWS-LC and the same package features as the standalone resolver.
environment=(/usr/bin/env -i PATH=/usr/bin:/bin HOME="$proof" CARGO_HOME="$proof/cache"
    RUSTC="$rustc" CARGO_TARGET_DIR="$proof/target" AWS_LC_SYS_STATIC=1
    AWS_LC_SYS_CMAKE_BUILDER=0 SOURCE_DATE_EPOCH=0)
rustls=(--manifest-path "$proof/source/Cargo.toml" --target "$triple")
crypto=(--manifest-path "$proof/crypto-source/Cargo.toml" --target "$triple")
unit fetch-rustls "${environment[@]}" "$cargo" fetch --locked "${rustls[@]}"
unit fetch-crypto "${environment[@]}" "$cargo" fetch --locked "${crypto[@]}"
environment+=(CARGO_NET_OFFLINE=true)
options=(--release --frozen --offline --jobs 1)
provider_unit rustls "${environment[@]}" \
    "RUSTFLAGS=-Cmetadata=rustls-ffi --remap-path-prefix=$proof/source=rustls-ffi --remap-path-prefix=$proof/cache=cargo-registry" \
    "$cargo" build "${rustls[@]}" "${options[@]}" --package rustls-ffi \
    --no-default-features --features aws-lc-rs,prefer-post-quantum
provider_unit crypto-test "${environment[@]}" "$cargo" test --lib "${crypto[@]}" "${options[@]}"
provider_unit crypto "${environment[@]}" "$cargo" build "${crypto[@]}" "${options[@]}"
sha256sum --check "$proof/locks.sha256" "$proof/tools.sha256"

release="$proof/target/$triple/release"
mkdir -p "$proof"/{rustls,crypto}/{include,lib}
cp "$proof/source/librustls/src/rustls.h" "$proof/rustls/include/"
cp "$proof/source/Cargo.lock" "$proof/rustls/"
cp "$release/librustls_ffi.a" "$proof/rustls/lib/"
cp "$proof/crypto-source/include/"pipelang_crypto{,_stream}.h "$proof/crypto/include/"
cp "$proof/crypto-source/Cargo.lock" "$proof/crypto/"
cp "$release/libpipelang_crypto.a" "$proof/crypto/lib/"
(
    cd "$proof/rustls"
    sha256sum include/rustls.h lib/librustls_ffi.a Cargo.lock > SHA256SUMS
)
(
    cd "$proof/crypto"
    sha256sum include/pipelang_crypto.h include/pipelang_crypto_stream.h lib/libpipelang_crypto.a Cargo.lock > SHA256SUMS
)

provider_unit rustls-boundary-build /usr/bin/cc -std=c11 -Wall -Wextra -Werror \
    -I"$proof/rustls/include" modules/tls/rustls/tests/NativeBoundary.c "$release/librustls_ffi.a" \
    -lgcc_s -lutil -lrt -lpthread -lm -ldl -o "$proof/rustls-boundary"
unit rustls-boundary "$proof/rustls-boundary"
provider_unit crypto-boundary-build /usr/bin/c++ -std=c++20 -O1 -g0 -fno-omit-frame-pointer \
    -fsanitize=address,undefined -fno-pie -no-pie -I"$proof/crypto/include" modules/crypto/tests/NativeBoundary.cpp \
    "$release/libpipelang_crypto.a" -ldl -pthread -lm -o "$proof/crypto-boundary"
unit crypto-boundary "$proof/crypto-boundary"
