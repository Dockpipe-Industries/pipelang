# shellcheck shell=sh
case " $fixture_selection " in
    *" all "*|*" json_library "*)
        executed_fixtures="$executed_fixtures json_library"
        for json_mode in normal sanitizer; do
            json_sanitizers=OFF
            if [ "$json_mode" = sanitizer ]; then
                json_sanitizers=ON
            fi

            json_build="$proof/json-library/$json_mode"
            unit "json-library-$json_mode-configure" "$PIPELANG_CMAKE" \
                -S "$PWD/tests/json" -B "$json_build" \
                -DCMAKE_PREFIX_PATH="$sdk" -DPipeLangModel_DIR="$sdk/lib/cmake/PipeLangModel" \
                -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" \
                -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
                -DPIPELANG_JSON_SANITIZERS="$json_sanitizers"
            unit "json-library-$json_mode-build" "$PIPELANG_CMAKE" --build "$json_build" --parallel 1 \
                --target json_registered_contracts
            inventory="$json_build/json-contracts.txt"
            test -s "$inventory"
            while IFS= read -r json_test <&3; do
                json_deadline=900
                case "$libraries_platform" in
                    linux/*) IFS= read -r json_deadline < "$json_build/test-timeouts/$json_test.seconds" ;;
                    macos/arm64) json_deadline=3 ;;
                    macos/x86_64)
                        json_deadline=3
                        if [ "$json_mode" = sanitizer ] && [ "$json_test" = json_maximum_input_contracts ]; then
                            json_deadline=8
                        fi
                        ;;
                esac
                set -- "$json_build/$json_test"
                if [ "$json_test" = json_document_writer_source_contracts ]; then
                    set -- "$@" "$json_build/json-document-writer-source-out.json"
                fi
                unit_with_deadline "$json_deadline" "json-library-$json_test-$json_mode-run" /usr/bin/env \
                    ASAN_OPTIONS="detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1" \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$@"
            done 3< "$inventory"
            if [ "$json_mode" = normal ]; then
                unit_with_deadline 60 json-library-large-array-run \
                    "$json_build/json_maximum_input_contracts" --large
                if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
                    unit json-profile-build "$PIPELANG_CMAKE" --build "$json_build" --parallel 1 \
                        --target json_installed_profiles
                    unit_with_deadline 600 json-profile-run "$PIPELANG_CMAKE" "-DBUILD=$json_build" \
                        -P "$platform_directory/json-installed-profile.cmake"
                fi
            fi
        done
        ;;
esac
