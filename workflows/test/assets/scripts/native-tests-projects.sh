# shellcheck shell=sh
projects_normal_deadline=900
projects_sanitizer_deadline=900
case "$PIPELANG_NATIVE_PLATFORM/$(uname -m)" in
    linux/x86_64|linux/aarch64|macos/arm64)
        projects_normal_deadline=2
        projects_sanitizer_deadline=3
        ;;
esac
unit native-numeric-generate "$build/sdk-tools/pipelang-sdk-tool-tests" --native-numeric-fixture "$sdk" "$proof/native-numeric"
compile_fixture_with_deadlines "$projects_normal_deadline" "$projects_sanitizer_deadline" native-numeric "$proof/native-numeric/main.cpp" "$proof/native-numeric/generated"
case " $fixture_selection " in
    *" all "*|*" native-numeric "*)
        if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "$(uname -m)" = x86_64 ]; then
            active_project="$proof/native-numeric/active"
            for active_mode in normal sanitizer; do
                active_sanitizers=OFF
                if [ "$active_mode" = sanitizer ]; then
                    active_sanitizers=ON
                fi
                active_build="$active_project/$active_mode"
                unit "active-numeric-$active_mode-configure" "$PIPELANG_CMAKE" -S "$active_project" \
                    -B "$active_build" -DCMAKE_PREFIX_PATH="$sdk" \
                    -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                    -DACTIVE_SANITIZERS="$active_sanitizers"
                unit "active-numeric-$active_mode-build" "$PIPELANG_CMAKE" --build "$active_build" --parallel 1
                if [ "$active_mode" = sanitizer ]; then
                    unit_with_deadline "$projects_sanitizer_deadline" active-numeric-sanitizer-run /usr/bin/env \
                        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
                        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$active_build/active_numeric"
                else
                    unit_with_deadline "$projects_normal_deadline" active-numeric-normal-run "$active_build/active_numeric"
                fi
            done
        else
            echo 'Active-host narrowing fixture requires Linux x86-64 SSE2'
        fi
        structured_project="$proof/native-numeric/structured-values"
        for structured_mode in normal sanitizer; do
            structured_sanitizers=OFF
            if [ "$structured_mode" = sanitizer ]; then
                structured_sanitizers=ON
            fi
            structured_build="$structured_project/$structured_mode"
            unit "structured-values-$structured_mode-configure" "$PIPELANG_CMAKE" -S "$structured_project" -B "$structured_build" \
                -DSTRUCTURED_SDK_PREFIX="$sdk" -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                -DSTRUCTURED_SANITIZERS="$structured_sanitizers"
            unit "structured-values-$structured_mode-build" "$PIPELANG_CMAKE" --build "$structured_build" --parallel 1
            for structured_executable in structured_values structured_headers; do
                if [ "$structured_mode" = sanitizer ]; then
                    unit_with_deadline "$projects_sanitizer_deadline" "structured-values-$structured_executable-sanitizer-run" /usr/bin/env \
                        ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                        "$structured_build/$structured_executable"
                else
                    unit_with_deadline "$projects_normal_deadline" "structured-values-$structured_executable-normal-run" "$structured_build/$structured_executable"
                fi
            done
        done
        fixed_array_project="$proof/native-numeric/fixed-arrays"
        for fixed_array_mode in normal sanitizer; do
            fixed_array_sanitizers=OFF
            if [ "$fixed_array_mode" = sanitizer ]; then
                fixed_array_sanitizers=ON
            fi
            fixed_array_build="$fixed_array_project/$fixed_array_mode"
            unit "fixed-arrays-$fixed_array_mode-configure" "$PIPELANG_CMAKE" -S "$fixed_array_project" -B "$fixed_array_build" \
                -DFIXED_ARRAY_SDK_PREFIX="$sdk" -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                -DFIXED_ARRAY_SANITIZERS="$fixed_array_sanitizers"
            unit "fixed-arrays-$fixed_array_mode-build" "$PIPELANG_CMAKE" --build "$fixed_array_build" --parallel 1
            for fixed_array_executable in fixed_arrays fixed_array_headers; do
                if [ "$fixed_array_mode" = sanitizer ]; then
                    unit_with_deadline "$projects_sanitizer_deadline" "fixed-arrays-$fixed_array_executable-sanitizer-run" /usr/bin/env \
                        ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                        "$fixed_array_build/$fixed_array_executable"
                else
                    unit_with_deadline "$projects_normal_deadline" "fixed-arrays-$fixed_array_executable-normal-run" "$fixed_array_build/$fixed_array_executable"
                fi
            done
        done
        for_loop_project="$proof/native-numeric/for-loops"
        for for_loop_mode in normal sanitizer; do
            for_loop_sanitizers=OFF
            if [ "$for_loop_mode" = sanitizer ]; then
                for_loop_sanitizers=ON
            fi
            for_loop_build="$for_loop_project/$for_loop_mode"
            unit "for-loops-$for_loop_mode-configure" "$PIPELANG_CMAKE" -S "$for_loop_project" -B "$for_loop_build" \
                -DFOR_LOOP_SDK_PREFIX="$sdk" -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                -DFOR_LOOP_SANITIZERS="$for_loop_sanitizers"
            unit "for-loops-$for_loop_mode-build" "$PIPELANG_CMAKE" --build "$for_loop_build" --parallel 1
            for for_loop_executable in for_loops for_loop_headers; do
                if [ "$for_loop_mode" = sanitizer ]; then
                    unit_with_deadline "$projects_sanitizer_deadline" "for-loops-$for_loop_executable-sanitizer-run" /usr/bin/env \
                        ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                        "$for_loop_build/$for_loop_executable"
                else
                    unit_with_deadline "$projects_normal_deadline" "for-loops-$for_loop_executable-normal-run" "$for_loop_build/$for_loop_executable"
                fi
            done
        done
        observation_project="$proof/native-numeric/observation"
        for observation_mode in normal sanitizer; do
            observation_sanitizers=OFF
            if [ "$observation_mode" = sanitizer ]; then
                observation_sanitizers=ON
            fi
            observation_build="$observation_project/$observation_mode"
            unit "ordinary-observation-$observation_mode-configure" "$PIPELANG_CMAKE" -S "$observation_project" \
                -B "$observation_build" -DCMAKE_PREFIX_PATH="$sdk" \
                -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                -DOBSERVATION_SANITIZERS="$observation_sanitizers"
            unit "ordinary-observation-$observation_mode-build" "$PIPELANG_CMAKE" --build "$observation_build" --parallel 1
            if [ "$observation_mode" = sanitizer ]; then
                unit_with_deadline "$projects_sanitizer_deadline" ordinary-observation-sanitizer-run /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$observation_build/ordinary_observation"
            else
                unit_with_deadline "$projects_normal_deadline" ordinary-observation-normal-run "$observation_build/ordinary_observation"
            fi
        done
        ;;
esac
unit project-generate "$build/sdk-tools/pipelang-sdk-tool-tests" --project-fixture "$sdk" "$proof/project"
compile_fixture_with_deadlines "$projects_normal_deadline" "$projects_sanitizer_deadline" project "$proof/project/main.cpp" "$proof/project/generated"
case " $fixture_selection " in
    *" all "*|*" project "*)
        documentation_proof="$proof/documentation"
        documentation_consumer="$proof/documentation-consumer"
        unit documentation-generate "$build/sdk-tools/pipelang-sdk-tool-tests" --documentation-fixture "$sdk" "$documentation_proof"
        unit documentation-consumer-configure "$PIPELANG_CMAKE" -S "$PWD/tests/documentation" \
            -B "$documentation_consumer" -DCMAKE_PREFIX_PATH="$sdk" \
            -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" \
            -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release
        unit documentation-consumer-build "$PIPELANG_CMAKE" --build "$documentation_consumer" --parallel 1
        unit_with_deadline "$projects_normal_deadline" documentation-consumer-run \
            "$documentation_consumer/documentation_consumer" "$documentation_proof"
        ;;
esac
case " $fixture_selection " in
    *" all "*|*" compiled-project "*)
        executed_fixtures="$executed_fixtures compiled-project"
        unit compiled-project-contracts "$build/sdk-tools/pipelang-sdk-tool-tests" \
            --compiled-project-contracts "$sdk" "$proof/compiled-project"
        for owner_mode in normal sanitizer; do
            owner_fixture="$proof/compiled-owner-$owner_mode"
            unit "compiled-owner-$owner_mode-prepare" "$build/sdk-tools/pipelang-sdk-tool-tests" \
                --compiled-owner-prepare "$sdk" "$owner_fixture" "$owner_mode"
            if [ "$owner_mode" = sanitizer ]; then
                unit_with_deadline "$projects_sanitizer_deadline" compiled-owner-sanitizer-run /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                    "$owner_fixture/consumer-build/owner_consumer"
            else
                unit_with_deadline "$projects_normal_deadline" compiled-owner-normal-run "$owner_fixture/consumer-build/owner_consumer"
            fi
        done
        if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
            for linked_owner_mode in normal sanitizer; do
                linked_owner_fixture="$proof/linked-runtime-owner-$linked_owner_mode"
                unit "linked-runtime-owner-$linked_owner_mode-prepare" "$build/sdk-tools/pipelang-sdk-tool-tests" \
                    --linked-runtime-prepare "$sdk" "$linked_owner_fixture" "$linked_owner_mode"
                if [ "$linked_owner_mode" = sanitizer ]; then
                    unit_with_deadline "$projects_sanitizer_deadline" linked-runtime-owner-sanitizer-run /usr/bin/env \
                        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
                        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                        "$linked_owner_fixture/consumer-build/linked_owner_consumer"
                else
                    unit_with_deadline "$projects_normal_deadline" linked-runtime-owner-normal-run \
                        "$linked_owner_fixture/consumer-build/linked_owner_consumer"
                fi
            done
        fi
        unit compiled-project-sanitizer-configure cmake -S "$proof/compiled-project" \
            -B "$proof/compiled-project/sanitizer" -DCMAKE_PREFIX_PATH="$sdk" \
            -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
            -DPIPELANG_COMPILED_FIXTURE_SANITIZERS=ON
        unit compiled-project-sanitizer-policy "$build/sdk-tools/pipelang-sdk-tool-tests" \
            --compiled-project-policy "$proof/compiled-project/sanitizer" sanitizer
        unit compiled-project-sanitizer-build cmake --build "$proof/compiled-project/sanitizer" --parallel 1
        for executable in consumer types_consumer compiled_peer; do
            unit_with_deadline "$projects_sanitizer_deadline" "compiled-project-$executable-sanitizer-run" /usr/bin/env \
                ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                "$proof/compiled-project/sanitizer/$executable"
        done
        unit pure-host-project-sanitizer-configure cmake -S "$proof/compiled-project/pure-host-values" \
            -B "$proof/compiled-project/pure-host-values/sanitizer" -DCMAKE_PREFIX_PATH="$sdk" \
            -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release -DPURE_HOST_SANITIZERS=ON
        unit pure-host-project-sanitizer-build cmake --build "$proof/compiled-project/pure-host-values/sanitizer" --parallel 1
        for executable in pure_header_only_test pure_compiled_test; do
            unit_with_deadline "$projects_sanitizer_deadline" "pure-host-project-$executable-sanitizer-run" /usr/bin/env \
                ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
                "$proof/compiled-project/pure-host-values/sanitizer/$executable"
        done
        ;;
esac
case " $fixture_selection " in
    *" all "*|*" project "*)
        unit openapi-installed-consumer "$PIPELANG_CMAKE" "-DSOURCE=$PWD" "-DPROOF=$proof/openapi" \
            "-DSDK=$sdk" "-DHOST_CXX=$PIPELANG_CXX" -P "$platform_directory/openapi-smoke.cmake"
        ;;
esac
