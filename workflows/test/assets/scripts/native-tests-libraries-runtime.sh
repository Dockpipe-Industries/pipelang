# shellcheck shell=sh
libraries_platform="$PIPELANG_NATIVE_PLATFORM/$(uname -m)"
run_testing_contract() {
    contract_budget_file=$1
    shift
    contract_deadline=900
    if [ -f "$contract_budget_file" ]; then
        IFS= read -r contract_deadline < "$contract_budget_file"
    fi
    unit_with_deadline "$contract_deadline" "$@"
}

if [ "$test_shard" != "libraries-core" ]; then
    # shellcheck source=./native-tests-libraries-json.sh
    . "$platform_directory/native-tests-libraries-json.sh"
fi
if [ "$test_shard" = "libraries-json" ]; then
    return 0
fi

case " $fixture_selection " in
    *" all "*|*" testing_library "*)
        executed_fixtures="$executed_fixtures testing_library"
        testing_package="$sdk/lib/cmake/PipeLangModel"
        test -f "$testing_package/PipeLangModelConfig.cmake"
        for testing_mode in normal sanitizer; do
            testing_sanitizers=OFF
            if [ "$testing_mode" = sanitizer ]; then
                testing_sanitizers=ON
            fi
            testing_build="$proof/testing-library/$testing_mode"
            unit "testing-library-$testing_mode-configure" "$PIPELANG_CMAKE" \
                -S "$PWD/tests/testing" -B "$testing_build" \
                -DCMAKE_PREFIX_PATH="$sdk" -DPipeLangModel_DIR="$testing_package" \
                -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
                -DPIPELANG_TESTING_SANITIZERS="$testing_sanitizers"
            unit "testing-library-$testing_mode-build" "$PIPELANG_CMAKE" --build "$testing_build" \
                --target testing_contracts testing_probe_contracts --parallel 1
            if [ "$testing_mode" = sanitizer ]; then
                run_testing_contract "$testing_build/test-timeouts/testing_contracts.seconds" \
                    testing-library-sanitizer-run /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$testing_build/testing_contracts"
                run_testing_contract "$testing_build/test-timeouts/testing_probe_contracts.seconds" \
                    testing-probe-library-sanitizer-run /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$testing_build/testing_probe_contracts"
            else
                run_testing_contract "$testing_build/test-timeouts/testing_contracts.seconds" \
                    testing-library-normal-run "$testing_build/testing_contracts"
                run_testing_contract "$testing_build/test-timeouts/testing_probe_contracts.seconds" \
                    testing-probe-library-normal-run "$testing_build/testing_probe_contracts"
            fi
        done
        ;;
esac
case " $fixture_selection " in
    *" all "*|*" testing_async_library "*)
        executed_fixtures="$executed_fixtures testing_async_library"
        testing_package="$sdk/lib/cmake/PipeLangModel"
        test -f "$testing_package/PipeLangModelConfig.cmake"
        for testing_mode in normal sanitizer; do
            testing_sanitizers=OFF
            if [ "$testing_mode" = sanitizer ]; then
                testing_sanitizers=ON
            fi
            testing_build="$proof/testing-async-library/$testing_mode"
            unit "testing-async-library-$testing_mode-configure" "$PIPELANG_CMAKE" \
                -S "$PWD/tests/testing-async" -B "$testing_build" \
                -DCMAKE_PREFIX_PATH="$sdk" -DPipeLangModel_DIR="$testing_package" \
                -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" -DCMAKE_BUILD_TYPE=Release \
                '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' \
                -DPIPELANG_TESTING_SANITIZERS="$testing_sanitizers"
            unit "testing-async-library-$testing_mode-build" "$PIPELANG_CMAKE" --build "$testing_build" \
                --target testing_async_contracts --parallel 1
            if [ "$testing_mode" = sanitizer ]; then
                run_testing_contract "$testing_build/test-timeouts/testing_async_contracts.seconds" \
                    testing-async-library-sanitizer-run /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$testing_build/testing_async_contracts"
            else
                run_testing_contract "$testing_build/test-timeouts/testing_async_contracts.seconds" \
                    testing-async-library-normal-run "$testing_build/testing_async_contracts"
            fi
        done
        ;;
esac
case "$runtime_selection" in
    all)
        library_normal_deadline=900
        library_sanitizer_deadline=900
        case "$libraries_platform/$runtime_linkage" in
            linux/x86_64/*|macos/x86_64/header-only|macos/arm64/header-only)
                library_normal_deadline=2
                library_sanitizer_deadline=3
                ;;
        esac
        for fixture in extended_collections parallel_runtime concurrent_runtime synchronization_runtime lazy_task_scope synchronous_host_scope initialization_budget_runtime execution_segments_runtime object_runtime object_transaction bounded_calls_runtime async_finally_runtime; do
            compile_fixture_with_deadlines "$library_normal_deadline" "$library_sanitizer_deadline" \
                "$fixture" "tests/native-models/$fixture.cpp" "$sdk/include"
        done
        compile_fixture_with_deadlines "$library_normal_deadline" "$library_sanitizer_deadline" \
            async_finally_storage_runtime tests/native-models/AsyncFinallyStorageTests.cpp "$sdk/include"
        ;;
    none) ;;
esac
