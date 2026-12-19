# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
text_buffer_source="$assets/TextBuffer.pipe"
for profile in debug release; do
    compile_lease "$text_buffer_source" TextBuffer read_text_buffer "$profile" "$work/text-buffer-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$assets" \
        "$assets/TemporaryTextBufferTest.cpp" "$work/text-buffer-$profile.o" -o "$work/text-buffer-$profile"
    env -i "$work/text-buffer-$profile"
    printf 'Transactional character buffers and scalar output passed in %s\n' "$profile"
done

reject_text_buffer() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/text-buffer-$label.pipe"
    local log="$work/text-buffer-$label.log"
    local object="$work/text-buffer-$label.o"
    sed "$rewrite" "$text_buffer_source" > "$source"
    if compile_lease "$source" TextBuffer read_text_buffer release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of text buffer %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_text_buffer capacity 's/addressOf(buffer), buffer.Length/addressOf(buffer), 3/' 'buffer length'
reject_text_buffer element 's/FixedArray<cchar, 4>/FixedArray<cint, 4>/' 'unsupported C entry parameter'
reject_text_buffer null 's/Ptr<Context>? context/Ptr<Context> context/' 'requires an optional'
