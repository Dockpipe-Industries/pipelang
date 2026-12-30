#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by verify-installed-binding.sh after the reference build. Keep
# fixture paths and manifest overrides local to this regression.
(
    set -euo pipefail
    proof="$proof/provider-services"
    mkdir -p "$proof/consumer/src"
    source="$proof/consumer/src/Entry.pipe"
    sed 's/public Class Entry {/public model Class Entry {\n    public Entry() {}\n    public int Hosted() { return Entry.Run(); }/' \
        "$assets/src/Entry.pipe" > "$source"
    compiler="$installed_sdk/share/pipelang-model/native-application/pipelang-objectc"
    common=(--project-root "$proof/consumer" --project-entry Entry.pipe --source-libraries "$references"
        --profile release --target "$host_target" --llc "$llc" --linker /usr/bin/ld)
    hosted=("$compiler" "${common[@]}" --host-symbol binding_host --entry BindingProof.Entry.Hosted)
    base=("$cli" build "${common[@]}" --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest")
    original_support=$support_archive
    for service in original pipelang_native_v19_file_write_atomic pipelang_native_v19_process_run; do
        directory="$proof/$service"
        mkdir "$directory"
        if [[ $service != original ]]; then
            support_archive="$directory/libfixture_support.a"
            manifest="$directory/native.json"
            cp "$archive" "$directory/libfixture.a"
            {
                echo "extern \"C\" void $service();"
                sed "/^    if (length/i\\    $service();" "$assets/FixtureCopy.cpp"
            } > "$directory/Support.cpp"
            "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -DFIXTURE_LOCAL_MARKER=2 \
                -c "$directory/Support.cpp" -o "$directory/support.o"
            /usr/bin/ar rcs "$support_archive" "$directory/support.o"
            /usr/bin/nm -u "$support_archive" > "$directory/imports"
            grep -Fq " U $service" "$directory/imports"
            write_manifest "$abi" "$host_target" fixture
        fi
        dependency=(--native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")")
        for mode in hosted executable; do
            command=("${hosted[@]}" --output "$directory/receiver.o")
            if [[ $mode == executable ]]; then
                command=("${base[@]}" --entry BindingProof.Entry.Run --output "$directory/app")
            fi
            result="$directory/app"
            if [[ $mode == hosted ]]; then
                result="$directory/receiver.o"
            fi
            if [[ $service != original ]]; then
                cp "$proof/original/${result##*/}" "$result"
            fi
            status=0
            "${command[@]}" "${dependency[@]}" > "$directory/$mode.stdout" 2> "$directory/$mode.log" || status=$?
            if [[ $service == original ]]; then
                test "$status" = 0
                test -s "$result"
                echo "$service $mode accepted"
            else
                test "$status" = 1
                test ! -s "$directory/$mode.stdout"
                grep -Fq "private runtime symbol in native dependency libfixture_support.a: $service" "$directory/$mode.log"
                cmp "$proof/original/${result##*/}" "$result"
                echo "$service $mode refused"
            fi
        done
    done

    # Keep both ABI markers valid while the selected entry is data. Neither
    # the hosted receiver nor the application may replace its previous output.
    directory="$proof/data-entry"
    mkdir "$directory"
    archive="$directory/libfixture.a"
    manifest="$directory/native.json"
    support_archive="$directory/libfixture_support.a"
    cp "$original_support" "$support_archive"
    cat > "$directory/DataEntry.cpp" <<'PROVIDER'
#include <pipelang/native/dependency_v1.h>

extern "C" const uint8_t pipelang_dependency_signature_v1_fixture = 1;
extern "C" const uint8_t pipelang_dependency_v1_fixture = 7;

PIPELANG_DEFINE_DEPENDENCY_V1(fixture_async)
{
    static_cast<void>(request);
    reply->outcome = PIPELANG_DEPENDENCY_FAILURE_V1;
}
PROVIDER
    "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -I"$installed_sdk/include" \
        -c "$directory/DataEntry.cpp" -o "$directory/entry.o"
    /usr/bin/ar rcs "$archive" "$directory/entry.o"
    write_manifest "$abi" "$host_target" fixture
    dependency=(--native-dependencies "$manifest" --native-dependencies-sha256 "$(digest "$manifest")")
    for mode in hosted executable; do
        if [[ $mode == hosted ]]; then
            command=("${hosted[@]}")
            output=receiver.o
        else
            command=("${base[@]}" --entry BindingProof.Entry.Run)
            output=app
        fi
        cp "$proof/original/$output" "$directory/$output"
        status=0
        "${command[@]}" "${dependency[@]}" --output "$directory/$output" > "$directory/$mode.log" 2>&1 || status=$?
        test "$status" = 1
        grep -Fxq 'pipelang-objectc: invalid linked native dependency operation: pipelang_dependency_v1_fixture' "$directory/$mode.log"
        cmp "$proof/original/$output" "$directory/$output"
        echo "data entry $mode refused"
    done
)
