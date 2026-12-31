#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
umask 077
scripts=$(cd "$(dirname "$0")" && pwd -P)
image=${1:?Supply the verified ARM64 service initramfs}
image=$(realpath -e -- "$image")
proof=${2:?Supply a fresh absolute output directory}
printf '%s  %s\n' c8df8956efebda6343be3c8a1f189f02d3cb48c203079cd42cded8dd2f45c9d3 "$image" | sha256sum --check --status
mkdir "$proof"
cd "$proof"
# Always format a newly created regular file. No host mount or loop device.
truncate -s 32M service.raw
test -f service.raw
mkfs.ext4 -q -L port-service service.raw
mkdir overlay
cd overlay
install -m 0755 "$scripts/arm64-disk-init.sh" disk-init
install -m 0644 "$scripts/arm64-disk-test.sh" disk-test
touch -d @0 disk-init disk-test
printf '%s\n' disk-init disk-test | cpio -o -H newc --quiet --reproducible --owner=0:0 | gzip -n > ../overlay.gz
cat "$image" ../overlay.gz > ../disk.gz
