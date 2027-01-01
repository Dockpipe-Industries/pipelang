#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Exercise the compiler's post-emission checks using real RV32 ELF objects.
set -euo pipefail
export LC_ALL=C

compiler=$1
llc=$2
source_path=$3
proof=$4
llvm=$(dirname "$llc")
mkdir "$proof"
cd "$proof"

"$compiler" --describe-target --target rv32imc-none > target.json
pin=$(sha256sum < target.json | cut -d' ' -f1)
options=(--target rv32imc-none --source "$source_path" --entry Select.Selection.Select
    --target-description "$proof/target.json" --target-description-sha256 "$pin")

if "$compiler" "${options[@]}" --runtime --llc "$llc" --output "$proof/runtime.o" > runtime.log 2>&1; then
    echo "Unexpectedly accepted a hosted runtime on RV32" >&2
    exit 1
fi
grep -F 'the native application runtime is unavailable for rv32imc-none' runtime.log
test ! -e runtime.o

# These programs must fail during source checking or lowering. An LLVM
# failure would hide a regression in the scalar profile's restrictions.
cat > reject-backend <<'EOF'
#!/usr/bin/env bash
touch "$BACKEND_MARKER"
exit 1
EOF
chmod +x reject-backend
export BACKEND_MARKER="$proof/backend-invoked"
for example in buffer recursion; do
    case "$example" in
        buffer)
            body='var bytes = ByteBuffer.FromUtf8("abc"); return bytes.Length;'
            diagnostic="native scalar backend requires int or bool values"
            ;;
        recursion)
            body='return Run(input);'
            diagnostic="native direct calls cannot be recursive outside an invocation"
            ;;
    esac
    cat > Probe.pipe <<EOF
public Class Probe {
    public static pure int Run(int input) {
        $body
    }
}
EOF
    cp Probe.pipe "$example.pipe"
    for profile in debug release; do
        log="$example-$profile.log"
        if "$compiler" --target rv32imc-none --source "$proof/Probe.pipe" --entry Probe.Probe.Run \
                --profile "$profile" --llc "$proof/reject-backend" --output "$proof/$example.o" > "$log" 2>&1; then
            echo "Unexpectedly accepted $profile $example" >&2
            exit 1
        fi
        grep -Fx "$proof/Probe.pipe:3: $diagnostic" "$log"
        test ! -e "$BACKEND_MARKER"
        test ! -e "$example.o"
    done
done

# Keep ISA and ABI attributes valid while changing the backend dependency.
cat > llc <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
case "$CONTROL" in
    external|weak)
        linkage=""
        if [[ "$CONTROL" == weak ]]; then
            linkage=extern_weak
        fi
        awk -v linkage="$linkage" '
            { print }
            /^block0:/ { print "  %allocation = call ptr @malloc(i32 16)" }
            END { print "declare " linkage " ptr @malloc(i32)" }
        ' ;;
    data|tls|startup)
        cat
        case "$CONTROL" in
            data) echo '@state = global i32 1' ;;
            tls) echo '@state = thread_local global i32 1' ;;
            startup) echo '@hook = global ptr null, section ".init_array"' ;;
        esac ;;
    unwind) sed '/^define /s/) nounwind/) /' ;;
    *) exit 2 ;;
esac | "$REAL_LLC" "$@"
EOF
chmod +x llc
export REAL_LLC="$llc"

for profile in debug release; do
    object="$proof/$profile.o"
    "$compiler" "${options[@]}" --profile "$profile" --llc "$llc" --output "$object"
    "$llvm/llvm-nm" --undefined-only "$object" > "$profile.imports"
    test ! -s "$profile.imports"
    "$llvm/llvm-readobj" --sections "$object" > "$profile.sections"
    if grep -F 'Name: .eh_frame ' "$profile.sections"; then
        exit 1
    fi
    sha256sum "$object" > "$profile.sha256"

    for control in external weak data tls startup unwind; do
        export CONTROL="$control"
        case "$control" in
            external|weak) reason="unavailable external symbol malloc" ;;
            data) reason="unexpected runtime section .sdata" ;;
            tls) reason="unexpected runtime section .tdata" ;;
            startup) reason="unexpected runtime section .init_array" ;;
            unwind) reason="unexpected runtime section .eh_frame" ;;
        esac
        log="$profile-$control.log"
        if "$compiler" "${options[@]}" --profile "$profile" --llc "$proof/llc" \
                --output "$object" > "$log" 2>&1; then
            echo "Unexpectedly accepted $profile $control" >&2
            exit 1
        fi
        grep -F "rv32imc-none scalar-only profile: $reason" "$log"
        sha256sum --check --status "$profile.sha256"
    done
done
