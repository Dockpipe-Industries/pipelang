#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compare direct object dependencies. The linked runtime has its own footprint.
set -euo pipefail
export LC_ALL=C

compiler=$1
llc=$2
proof=$3
llvm=$(dirname "$llc")
assets=$(cd "$(dirname "$0")/.." && pwd -P)
scripts="$assets/scripts"
mkdir "$proof"
cd "$proof"

cat > llc <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
tee "$LAYOUT_IR" | "$LAYOUT_LLC" "$@"
EOF
chmod +x llc
export LAYOUT_LLC="$llc"

cat > expected.imports <<'EOF'
pipelang_native_v19_allocate_receiver
pipelang_native_v19_begin_cleanup
pipelang_native_v19_begin_construction
pipelang_native_v19_bytes
pipelang_native_v19_construction_status
pipelang_native_v19_end_cleanup
pipelang_native_v19_enter_byte_frame
pipelang_native_v19_finish_construction
pipelang_native_v19_integer
pipelang_native_v19_invalid_optional_value
pipelang_native_v19_invalidate_byte_roots
pipelang_native_v19_leave_byte_frame
pipelang_native_v19_list_append
pipelang_native_v19_list_read
pipelang_native_v19_owned_equal
pipelang_native_v19_route_fault
pipelang_native_v19_step
pipelang_native_v19_step_with_byte_roots
pipelang_native_v19_text_operation
pipelang_native_v19_track_receiver
pipelang_native_v19_uint32
EOF

for target in linux-x64 linux-arm64 windows-x64 windows-arm64 macos-x64 macos-arm64; do
    extension=o
    case "$target" in
        linux-x64) format=elf64-x86-64 ;;
        linux-arm64) format=elf64-littleaarch64 ;;
        windows-x64)
            extension=obj
            format=COFF-x86-64
            ;;
        windows-arm64)
            extension=obj
            format=COFF-ARM64
            ;;
        macos-x64) format='Mach-O 64-bit x86-64' ;;
        macos-arm64) format='Mach-O arm64' ;;
    esac
    mkdir "$proof/$target"
    cd "$proof/$target"
    "$compiler" --describe-target --target "$target" --target-capabilities none > target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    for profile in debug release; do
        object="$profile.$extension"
        export LAYOUT_IR="$PWD/$profile.ll"
        "$compiler" --source "$assets/SharedSemantics.pipe" --entry NativeProof.SharedSemantics.App.Run \
            --target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin" \
            --runtime --profile "$profile" --llc "$proof/llc" --output "$PWD/$object"
        bash "$scripts/check-native-layout.sh" "$llc" "$LAYOUT_IR" "$profile-layout"
        "$llvm/llvm-readobj" --file-headers --sections "$object" > "$profile.sections"
        grep -Fx "Format: $format" "$profile.sections"
        if grep -E 'Name: (\.init_array|\.preinit_array|\.ctors|\.CRT|\.tls|\.tdata|\.tbss|__mod_init_func|__thread)' "$profile.sections"; then
            echo "Unexpected initializer or thread-local data for $target/$profile" >&2
            exit 1
        fi
        "$llvm/llvm-nm" --undefined-only --just-symbol-name "$object" > "$profile.raw"
        if [[ "$target" == macos-* ]]; then
            sed 's/^_pipelang_/pipelang_/' "$profile.raw" | sort > "$profile.imports"
        else
            sort "$profile.raw" > "$profile.imports"
        fi
        diff -u "$proof/expected.imports" "$profile.imports"
    done
    sha256sum "debug.$extension" "release.$extension" > objects.sha256
done
