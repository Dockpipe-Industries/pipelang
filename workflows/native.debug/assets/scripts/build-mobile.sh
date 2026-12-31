#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Unsigned cross-link fixtures. The iOS SDK version below is synthetic.
set -euo pipefail
export LC_ALL=C
compiler=$1
llc=$2
linkers=$3
proof=$4
assets=$(cd "$(dirname "$0")/.." && pwd -P)
llvm=$(dirname "$llc")
select_source="$assets/../../../examples/native/Select.pipe"
mkdir "$proof"
cd "$proof"
sha256sum "$compiler" "$llc" "$linkers/ld.lld" "$linkers/ld64.lld" "$select_source" \
    "$assets/Legacy.pipe" "$assets/TelemetryAlarm.pipe" "$assets/run-checks.ll" > inputs.sha256

reject() {
    local name=$1 reason=$2
    shift 2
    if "$@" > "$name.log" 2>&1; then
        echo "Unexpected success for $target $name" >&2
        exit 1
    fi
    grep -F -- "$reason" "$name.log"
}
cat > substitute <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
cat >/dev/null
cat "$SUBSTITUTE"
EOF
chmod +x substitute


check_apple() {
    local binary=$1
    "$llvm/llvm-objdump" --macho --private-headers "$binary" > "$binary.headers"
    grep -Eq "^ +platform $platform$" "$binary.headers"
    grep -Eq '^ +minos 16\.0$' "$binary.headers"
    if grep -Eq 'LC_CODE_SIGNATURE|LC_LOAD_DYLIB' "$binary.headers"; then
        echo "Unexpected signing or framework dependency in $binary" >&2
        exit 1
    fi
}

link_apple() {
    library=libProbe.dylib
    ZERO_AR_DATE=1 "$linkers/ld64.lld" -arch arm64 -platform_version "$environment" 16.0 16.0 \
        -oso_prefix "$PWD/" \
        -no_adhoc_codesign -dylib -install_name @rpath/libProbe.dylib "${objects[@]}" -o "$library"
    check_apple "$library"
    if grep -Fq -- "$PWD/" "$library"; then
        echo "Build directory leaked into $library" >&2
        exit 1
    fi
    "$llvm/dsymutil" "$library" -o symbols.dSYM
    symbols="symbols.dSYM/Contents/Resources/DWARF/$library"
    "$llvm/llvm-dwarfdump" --uuid "$library" "$symbols" > uuids
    awk '/^UUID:/ {if (++count == 1) id=$2; else if ($2 != id) exit 1} END {if (count != 2) exit 1}' uuids
    "$llvm/llvm-nm" -g "$library" > exports
    sha256sum "$symbols" >> artifacts.sha256
}

link_android() {
    library=libProbe.so
    "$linkers/ld.lld" -shared --no-undefined -z max-page-size=16384 -z separate-code -z noexecstack \
        --build-id=sha1 -soname "$library" "${objects[@]}" -o "$library"
    "$llvm/llvm-readelf" -hSlnd "$library" > "$library.headers"
    grep -Eq 'Build ID: [0-9a-f]{40}$' "$library.headers"
    grep -Fq 'Library soname: [libProbe.so]' "$library.headers"
    if grep -Eq 'NEEDED|TEXTREL|GLIBC_' "$library.headers"; then
        echo "Unexpected dependency or text relocation in $library" >&2
        exit 1
    fi
    awk '
        $1 == "LOAD" {
            if ($NF != "0x4000" || $0 ~ /W *E/) exit 1
            loads++
        }
        $1 == "GNU_STACK" && $7 == "RW" {stack++}
        END {if (loads < 2 || stack != 1) exit 1}
    ' "$library.headers"
    "$llvm/llvm-objcopy" --dump-section .pipelang.android=markers "$library"
    printf '%s%s%s' "$triple" "$triple" "$triple" | cmp - markers
    "$llvm/llvm-nm" -D "$library" > exports
    symbols=$library
}

check_symbols() {
    local address
    "$llvm/llvm-dwarfdump" --verify "$symbols" > dwarf.log
    "$llvm/llvm-dwarfdump" --debug-line "$symbols" > lines
    address=$(awk '
        /name: "/ {alarm = ($NF == "\"TelemetryAlarm.pipe\"")}
        alarm && /^0x/ && $2 > 0 && !/end_sequence/ {print $1; exit}
    ' lines)
    test -n "$address"
    echo "$address" > address
    "$llvm/llvm-symbolizer" --obj="$symbols" "$address" > location
    grep -Fxq NativeProof.TelemetryAlarm.Alarm.Next location
    grep -Eq 'TelemetryAlarm\.pipe:[1-9][0-9]*:' location
    for entry in Select.Selection.Select Legacy.Legacy.Echo NativeProof.TelemetryAlarm.Alarm.Next; do
        grep -Fq "$entry" exports
    done
}

targets=(android-arm64 android-x64 ios-arm64 ios-sim-arm64)
for target in "${targets[@]}"; do
    mkdir "$proof/$target"
    cd "$proof/$target"
    environment=android
    floor=26
    arch=arm64
    case "$target" in
        android-arm64)
            abi=arm64-v8a
            triple=aarch64-unknown-linux-android26
            ;;
        android-x64)
            arch=x86-64
            abi=x86_64
            triple=x86_64-unknown-linux-android26
            ;;
        ios-*)
            environment=ios
            platform=ios
            floor=16.0.0
            abi=darwin-arm64
            triple=arm64-apple-ios16.0.0
            if [[ "$target" == ios-sim-arm64 ]]; then
                environment=ios-simulator
                platform=iossimulator
                triple+=-simulator
            fi
            ;;
    esac
    "$compiler" --describe-target --target "$target" > target.json
    jq -e --arg target "$target" --arg triple "$triple" --arg env "$environment" \
        --arg floor "$floor" --arg arch "$arch" --arg abi "$abi" '
        .id == $target and .machine.triple == $triple and .machine.architecture == $arch and
        .machine.abi == $abi and .machine.pointer_bits == 64 and .machine.pipelang_int_bits == 64 and
        .environment.name == $env and .environment.deployment_floor == $floor and .environment.sysroot == null and
        .runtime.profile == "scalar-only" and .runtime.allowed_capabilities == []
    ' target.json
    pin=$(sha256sum < target.json | cut -d' ' -f1)
    arguments=(--target "$target" --target-description "$PWD/target.json" --target-description-sha256 "$pin")
    for profile in debug release; do
        mkdir "$proof/$target/$profile"
        cd "$proof/$target/$profile"
        objects=()
        for name in Select Legacy TelemetryAlarm; do
            source="$assets/$name.pipe"
            case "$name" in
                Select)
                    source=$select_source
                    entry=Select.Selection.Select
                    ;;
                Legacy) entry=Legacy.Legacy.Echo ;;
                TelemetryAlarm) entry=NativeProof.TelemetryAlarm.Alarm.Next ;;
            esac
            "$compiler" "${arguments[@]}" --source "$source" --entry "$entry" --llc "$llc" \
                --profile "$profile" --output "$PWD/$name.o"
            if [[ "$environment" != android ]]; then
                check_apple "$name.o"
            fi
            objects+=("$name.o")
        done
        # LLD can accept a device object for a simulator link and relabel it.
        # Check the actual linker inputs while their original markers remain.
        sha256sum "${objects[@]}" > link-inputs.sha256
        while read -r digest file; do
            "$compiler" --check-object-target "${arguments[@]}" \
                --object "$PWD/$file" --object-sha256 "$digest"
        done < link-inputs.sha256
        if [[ "$environment" == android ]]; then
            link_android
        else
            link_apple
        fi
        sha256sum --check --status link-inputs.sha256
        check_symbols
        sha256sum "${objects[@]}" "$library" >> artifacts.sha256
        echo "$target $profile $(tail -n +2 location)"
    done
    cd "$proof/$target"
    reject runtime 'runtime is unavailable' "$compiler" "${arguments[@]}" --runtime --llc "$llc" \
        --source "$select_source" --entry Select.Selection.Select --output "$PWD/release/Select.o"
    reject filesystem 'has no runtime for filesystem' "$compiler" --target "$target" --describe-target --target-capabilities filesystem
done

# Exercise both directions of same-CPU desktop and mobile substitution.
for target in linux-arm64 linux-x64 macos-arm64 linux-rv64gc; do
    mkdir -p "$proof/$target/release"
    cd "$proof/$target"
    "$compiler" --target "$target" --describe-target > target.json
    "$compiler" --target "$target" --source "$select_source" --entry Select.Selection.Select \
        --profile release --llc "$llc" --output "$PWD/release/Select.o"
    (cd release && sha256sum Select.o > artifacts.sha256)
done

for target in "${targets[@]}" linux-arm64 linux-x64 macos-arm64 linux-rv64gc; do
    cd "$proof/$target"
    arguments=(--target "$target" --source "$select_source" --entry Select.Selection.Select
        --output "$PWD/release/Select.o" --llc "$proof/substitute")
    case "$target" in
        android-*) family=(android-arm64 android-x64 "linux-${target#android-}" linux-rv64gc) ;;
        linux-rv64gc) family=("${targets[@]}") ;;
        linux-*) family=("android-${target#linux-}") ;;
        *) family=(ios-arm64 ios-sim-arm64 macos-arm64 linux-rv64gc) ;;
    esac
    for other in "${family[@]}"; do
        if [[ "$other" == "$target" ]]; then
            continue
        fi
        export SUBSTITUTE="$proof/$other/release/Select.o"
        reject "$other-object" "LLVM did not produce a relocatable object for $target" "$compiler" "${arguments[@]}"
        descriptor="$proof/$other/target.json"
        pin=$(sha256sum < "$descriptor" | cut -d' ' -f1)
        reject "$other-settings" 'target description does not match' "$compiler" "${arguments[@]}" \
            --target-description "$descriptor" --target-description-sha256 "$pin"
    done
    if [[ "$target" == android-* ]]; then
        "$llvm/llvm-objcopy" --remove-section .pipelang.android release/Select.o untagged.o
        export SUBSTITUTE="$PWD/untagged.o"
        reject untagged 'Expected an Android ELF object' "$compiler" "${arguments[@]}"
        jq -jr '.machine.triple | sub("26$";"27")' target.json > higher-api
        "$llvm/llvm-objcopy" --update-section .pipelang.android=higher-api release/Select.o newer.o
        export SUBSTITUTE="$PWD/newer.o"
        reject newer 'Expected an Android ELF object' "$compiler" "${arguments[@]}"
    elif [[ "$target" == ios-* ]]; then
        # Produce an authentic newer Mach-O minimum on the same platform.
        triple=$(jq -r '.machine.triple | sub("16[.]0[.]0";"17.0.0")' target.json)
        "$llc" -filetype=obj -mtriple="$triple" "$assets/run-checks.ll" -o newer.o
        export SUBSTITUTE="$PWD/newer.o"
        reject newer 'Expected LC_BUILD_VERSION' "$compiler" "${arguments[@]}"
    fi
    if [[ "$target" == ios-* || "$target" == macos-arm64 ]]; then
        triple=$(jq -r '.machine.triple | sub("^arm64-";"arm64e-")' target.json)
        "$llc" -filetype=obj -mtriple="$triple" "$assets/run-checks.ll" -o arm64e.o
        "$llvm/llvm-readobj" --file-headers arm64e.o > arm64e.headers
        grep -Fq 'CPU_SUBTYPE_ARM64E' arm64e.headers
        export SUBSTITUTE="$PWD/arm64e.o"
        reject arm64e "LLVM did not produce a relocatable object for $target" "$compiler" "${arguments[@]}"
    fi
    (cd release && sha256sum --check --status artifacts.sha256)
done

cd "$proof"
for target in rv64-android-reserved rv64-ios-reserved; do
    for other in android-arm64 ios-arm64 ios-sim-arm64 linux-rv64gc; do
        descriptor="$proof/$other/target.json"
        pin=$(sha256sum < "$descriptor" | cut -d' ' -f1)
        reject "$target-$other" 'reserved for readiness checks' "$compiler" --target "$target" \
            --target-description "$descriptor" --target-description-sha256 "$pin" --source "$select_source" \
            --entry Select.Selection.Select --output "$proof/reserved.o" --llc "$llc"
        test ! -e "$proof/reserved.o"
    done
done
sha256sum --check --status "$proof/inputs.sha256"
