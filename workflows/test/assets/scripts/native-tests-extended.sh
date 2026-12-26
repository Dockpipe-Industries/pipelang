# shellcheck shell=sh
unit extended-generate "$build/sdk-tools/pipelang-extended-tests" "$PWD" "$sdk" "$proof/extended"
extended_platform="$PIPELANG_NATIVE_PLATFORM/$(uname -m)"
for fixture in composition interpolation parallel_source collections_source mixed concurrent_source synchronization_source objects_source objects_composition interfaces_source synchronous_host_objects initialization_budget_objects list_read_objects uint32_objects foundation foundation_objects byte_buffers byte_buffer_objects result_interface result_propagation_worker result_propagation typed_host_errors byte_buffer_iteration context_owner_source; do
    case "$extended_platform" in
        linux/x86_64|linux/aarch64|macos/x86_64|macos/arm64)
            extended_sanitizer_deadline=3
            case "$extended_platform/$fixture" in
                linux/aarch64/list_read_objects) extended_sanitizer_deadline=10 ;;
                macos/x86_64/list_read_objects) extended_sanitizer_deadline=5 ;;
            esac
            compile_fixture_with_deadlines 2 "$extended_sanitizer_deadline" "$fixture" \
                "tests/native-models/$fixture.cpp" "$proof/extended"
            ;;
        *) compile_fixture "$fixture" "tests/native-models/$fixture.cpp" "$proof/extended" ;;
    esac
done

compile_fixture_with_deadlines 2 3 context_ownership tests/native-models/ContextOwnershipTests.cpp "$proof/extended"
compile_fixture_with_deadlines 2 3 context_publication tests/native-models/ContextPublicationTests.cpp "$proof/extended"
