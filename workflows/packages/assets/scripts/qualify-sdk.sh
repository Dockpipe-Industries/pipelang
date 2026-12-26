#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
scripts=workflows/packages/assets/scripts
source workflows/packages/assets/scripts/independent-target.sh
export PIPELANG_INDEPENDENT_ARCH=${PIPELANG_INDEPENDENT_ARCH:-$(uname -m)}
select_independent_target "$(uname -sm)" "$PIPELANG_INDEPENDENT_ARCH"
mkdir "$scratch/source" "$scratch/proof"
git archive HEAD | tar -x -C "$scratch/source"
docker build --iidfile "$scratch/image" - < "$scripts/Dockerfile"
image=$(cat "$scratch/image")
sandbox=(docker run --rm --pull never --network none --cpus 4 --memory 8g
    --env PIPELANG_INDEPENDENT_ARCH --user "$(id -u):$(id -g)" --workdir /repo
    -v "$scratch/source:/repo:ro" -v "$scratch/proof:/proof")

"${sandbox[@]}" "$image" bash "$scripts/test-independent-sdk.sh" /proof

# Only the test peer needs static OpenSSL. The builder verifies its pinned digest.
curl --disable --fail --silent --show-error --location --proto '=https' --max-time 180 \
    --max-filesize 67108864 --output "$scratch/openssl.tar.gz" \
    https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz
mkdir "$scratch/proof/peer"
"${sandbox[@]}" -v "$scratch/openssl.tar.gz:/openssl.tar.gz:ro" "$image" \
    bash "$scripts/test-provider.sh" /proof/relocated /proof/peer /openssl.tar.gz
"${sandbox[@]}" --add-host 00000000000000000000000000000000.r2.cloudflarestorage.com:127.0.0.1 \
    "$image" bash "$scripts/test-network.sh" /proof/relocated /proof/consumer /proof/peer
