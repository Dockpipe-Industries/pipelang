# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
compile_lease() {
    "$compiler" --source "$1" --entry "NativeProof.X11.$2.Run" --target linux-x64 \
        --c-interop-cxx "$cxx" --c-interop-symbol "$3" --c-interop-include "$sdk/include" \
        --c-interop-include "$assets" --profile "$4" --output "$5"
}
