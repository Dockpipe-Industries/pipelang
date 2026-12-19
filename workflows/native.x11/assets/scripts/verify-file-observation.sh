# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# glibc attaches attributes to both an acquisition and its status queries.
for profile in debug release; do
    compile_lease "$assets/FileObservation.pipe" FileObservation observe_file "$profile" "$work/file-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread \
        "$assets/TemporaryFileObservationTest.cpp" "$work/file-$profile.o" -o "$work/file-$profile"
    env -i "$work/file-$profile"
    printf 'Attributed C library imports passed in %s\n' "$profile"
done

# Keep the imported return type strict even for a noexcept function.
sed 's/cint feof(/clong feof(/;s/cint ended =/clong ended =/;s/ended != 0/ended != toCLong(0)/' \
    "$assets/FileObservation.pipe" > "$work/wrong-file-result.pipe"
if compile_lease "$work/wrong-file-result.pipe" FileObservation observe_file release \
    "$work/wrong-file-result.o" > "$work/wrong-file-result.log" 2>&1; then
    printf 'Unexpected acceptance of an incompatible C result type\n' >&2
    exit 1
fi
grep -F 'C signature mismatch for feof' "$work/wrong-file-result.log"
test ! -e "$work/wrong-file-result.o"
