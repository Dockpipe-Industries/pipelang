#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Qualification cross-build using the runtime object list from the
# CMake Unix Makefiles shared target. No host libraries enter this link.
set -euo pipefail
export LC_ALL=C
root=$(cd "$(dirname "$0")/../../../.." && pwd -P)
plan=${1:?Supply the shared target link.txt}
cross=${2:?Supply the extracted GCC 13 cross toolchain}
headers=${3:?Supply the Linux kernel include directory}
guest=${4:?Supply the guest sysroot}
llvm=${5:?Supply the LLVM bin directory}
proof=${6:?Supply a fresh absolute output path}
target=${7:?Supply the Linux cross target}
case "$target" in
    linux-arm64)
        triple=aarch64-linux-gnu
        loader=ld-linux-aarch64.so.1
        flags=(-isystem "$headers")
        ;;
    linux-rv64gc)
        triple=riscv64-linux-gnu
        loader=ld-linux-riscv64-lp64d.so.1
        flags=(-march=rv64gc -mabi=lp64d)
        ;;
    *)
        echo "Unsupported Linux runtime cross-build target $target" >&2
        exit 2
        ;;
esac
mkdir "$proof"
cd "$proof"
cxx="$cross/usr/bin/$triple-g++-13"
gcc="$cross/usr/lib/gcc-cross/$triple/13"
sdk="$cross/usr/$triple/lib"
sys="$guest/lib"
model="$root/sdk/pipeview/model/native"
tr ' ' '\n' < "$plan" | sed -n '
    s|^CMakeFiles/pipelang_native_app_runtime.dir/native/\(.*\.cpp\)\.o$|sdk/pipeview/model/native/\1|p
    s|^json/CMakeFiles/pipelang_json_objects.dir/\(.*\.cpp\)\.o$|modules/json/\1|p
' > sources
mapfile -t files < sources
test "${#files[@]}" = 24
test "$(tr ' ' '\n' < "$plan" | grep -c '\.o$')" = "${#files[@]}"
sha256sum "${files[@]/#/$root/}" "$cxx" "$plan" "$model/native-app-runtime.exports" \
    "$llvm/ld.lld" "$sdk/"{crti.o,crtn.o,libc_nonshared.a} "$gcc/"{crtbeginS.o,crtendS.o,libgcc.a} \
    "$sys/"{libstdc++.so.6,libm.so.6,libgcc_s.so.1,libc.so.6,"$loader"} > inputs.sha256
objects=()
for source in "${files[@]}"; do
    object="${source##*/}.o"
    test ! -e "$object"
    echo "$object"
    "$cxx" "${flags[@]}" --sysroot="$cross" -I"$root/src/native/third_party" \
        -I"$root/modules/json/include" -I"$model/include" -DPIPELANG_REQUIRE_LINUX_PROCESS \
        -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Wpedantic -Werror -fPIC \
        -ffunction-sections -fdata-sections -c "$root/$source" -o "$object"
    objects+=("$object")
done
"$llvm/llvm-ar" rcs libpipelang_native_app_runtime.a "${objects[@]}"
# The application provides pipelang_native_v19_entry. The guest unwinder
# needs PT_GNU_EH_FRAME to propagate failures through this shared object.
runtime=libpipelang_native_app_runtime.so.19
"$llvm/ld.lld" -shared --eh-frame-hdr -soname "$runtime" --version-script="$model/native-app-runtime.exports" \
    --gc-sections -z noexecstack -z relro "$sdk/crti.o" "$gcc/crtbeginS.o" \
    "${objects[@]}" "$sys/"{libstdc++.so.6,libm.so.6,libgcc_s.so.1,libc.so.6,"$loader"} \
    "$sdk/libc_nonshared.a" "$gcc/libgcc.a" "$gcc/crtendS.o" "$sdk/crtn.o" -o "$runtime"
"$llvm/llvm-readobj" --program-headers --needed-libs "$runtime" > headers.log
grep -Fq PT_GNU_EH_FRAME headers.log
sha256sum --check --status inputs.sha256
sha256sum "$runtime"
