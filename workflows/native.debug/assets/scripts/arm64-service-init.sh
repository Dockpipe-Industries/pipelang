#!/bin/sh
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# PID 1 for the isolated ARM64 qualification initramfs only.
set -eu
export PATH=/bin
test "$$" = 1
busybox mount -t proc proc /proc
busybox grep -qw pipelang_service_guest /proc/cmdline
busybox mount -t devtmpfs devtmpfs /dev
busybox mount -t tmpfs -o size=4m tmpfs /work
busybox chown 1200:1200 /work
busybox uname -a
busybox sha256sum -c /inputs.sha256
cd /work
for mode in static shared; do
    for profile in debug release; do
        name="$mode-$profile"
        busybox mkdir -p "$name/data"
        busybox mount -t tmpfs -o size=16k tmpfs "$name/data"
        busybox chown 1200:1200 "$name" "$name/data"
        busybox su -s /bin/sh service -c "exec busybox setpriv --nnp /bin/sh /exercise $name"
        busybox umount "$name/data"
    done
done
echo 'PL-PORT guest completed'
busybox poweroff -f
