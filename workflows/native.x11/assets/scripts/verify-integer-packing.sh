# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
for profile in debug release; do
    compile_lease "$assets/IntegerPacking.pipe" IntegerPacking pack_integer "$profile" "$work/packing-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread \
        "$assets/TemporaryIntegerPackingTest.cpp" "$work/packing-$profile.o" -o "$work/packing-$profile"
    env -i "$work/packing-$profile"
    printf 'Checked multiplication and unsigned packing passed in %s\n' "$profile"
done

sed 's/cuint packed = toCUInt(value) << shift;/cuint packed = toCUInt(value << amount);/' \
    "$assets/IntegerPacking.pipe" > "$work/signed-shift.pipe"
if compile_lease "$work/signed-shift.pipe" IntegerPacking pack_integer release \
    "$work/signed-shift.o" > "$work/signed-shift.log" 2>&1; then
    echo 'Unexpected acceptance of a signed shift' >&2
    exit 1
fi
grep -F 'unsupported C interop binary operation' "$work/signed-shift.log"
test ! -e "$work/signed-shift.o"
