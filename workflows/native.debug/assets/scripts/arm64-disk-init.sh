#!/bin/sh
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only PID 1 in the QEMU qualification image may mount this scratch disk.
set -eu
export PATH=/bin
test "$$" = 1
busybox mount -t proc proc /proc
busybox grep -qw pipelang_service_guest /proc/cmdline
busybox mount -t devtmpfs devtmpfs /dev
busybox sha256sum -c /inputs.sha256
busybox uname -a
phase=$(busybox sed -n 's/.*service_phase=\([a-z]*\).*/\1/p' /proc/cmdline)
case "$phase" in
    seed|interrupt|recover) ;;
    *) exit 1 ;;
esac
busybox mount -t ext4 -o nodev,nosuid,noexec /dev/vda /work
busybox grep '^/dev/vda /work ext4 rw,' /proc/mounts
if [ "$phase" = seed ]; then
    busybox mkdir /work/service
    busybox chown 1200:1200 /work/service
fi
if [ "$phase" = recover ]; then
    busybox mkdir /tmp
    busybox chmod 1777 /tmp
    busybox mount -o remount,ro /work
    busybox grep '^/dev/vda /work ext4 ro,' /proc/mounts
    busybox su -s /bin/sh service -c 'exec busybox setpriv --nnp /bin/sh /disk-test readonly'
    busybox mount -o remount,rw,nodev,nosuid,noexec /work
    busybox grep '^/dev/vda /work ext4 rw,' /proc/mounts
fi
busybox su -s /bin/sh service -c "exec busybox setpriv --nnp /bin/sh /disk-test $phase"
test "$phase" != interrupt
busybox umount /work
echo "PORT-DISK $phase unmounted"
busybox poweroff -f
