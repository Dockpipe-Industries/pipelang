#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
scripts=$(cd "$(dirname "$0")" && pwd -P)
busybox=${1:?Supply the ARM64 static BusyBox}
services=${2:?Supply the verified service campaign directory}
guest=${3:?Supply the ARM64 runtime sysroot}
busybox=$(realpath -e -- "$busybox")
services=$(realpath -e -- "$services")
guest=$(realpath -e -- "$guest")
proof=${4:?Supply a fresh absolute output path}
runtime=libpipelang_native_app_runtime.so.19
umask 022
printf '%s  %s\n' 52151e7f322f926b64049cdaa1410dc3ea6485525e0624b05813791c219ae933 "$busybox" | sha256sum --check --status
printf '%s  %s\n' c99cb5582ed44b96a271c0427806de1ec123077ed52e22eb0e3de1582c1fda5e "$guest/system.sha256" | sha256sum --check --status
mkdir "$proof"
cd "$proof"
mkdir -p root/{apps,bin,dev,etc,lib,proc,work}
install -m 0755 "$busybox" root/bin/busybox
ln -s busybox root/bin/sh
install -m 0755 "$scripts/arm64-service-init.sh" root/init
install -m 0644 "$scripts/arm64-service-exercise.sh" root/exercise
printf 'root:x:0:0:root:/:/bin/sh\nservice:x:1200:1200:service:/work:/bin/sh\n' > root/etc/passwd
printf 'root:x:0:\nservice:x:1200:\n' > root/etc/group
cp -L "$guest/lib/"{libc.so.6,libm.so.6,libgcc_s.so.1,libstdc++.so.6,ld-linux-aarch64.so.1} root/lib/
sed 's|  /|  ./|' "$guest/system.sha256" > libraries.sha256
for profile in debug release; do
    for mode in static shared; do
        source="$services/linux-arm64/$profile"
        destination="root/apps/$mode-$profile"
        mkdir "$destination"
        if [[ $mode == shared ]]; then
            source="$services/linux-arm64-shared/$profile"
            printf '%s  %s\n' 1f8ec26ada5a1f2beee3eb774a8bd1027340a4aea355a418b6e1bcbfab98955a "$source/$runtime" | sha256sum --check --status
            install -m 0644 "$source/$runtime" "$destination/"
        fi
        (cd "$source" && sha256sum --check --status service.sha256)
        install -m 0755 "$source/service" "$destination/"
    done
done
cd root
sha256sum --check --status ../libraries.sha256
find apps bin etc lib init exercise -type f -print0 | sort -z | xargs -0 sha256sum > inputs.sha256
find . -exec touch -h -d @0 {} +
find . -print0 | sort -z | cpio --null --quiet --reproducible --owner=0:0 -o -H newc | gzip -n > ../guest.gz
