#!/usr/bin/env sh
set -eu
platform_directory=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$platform_directory/../../../build/assets/scripts/platform.sh"
. "$platform_directory/../../../build/assets/scripts/cxx-resource-profile.sh"
test_shard=${PIPELANG_NATIVE_TEST_SHARD-all}
case "$test_shard" in
    all|language|extended|projects|compiler|libraries-runtime) ;;
    *) echo "Unknown native test shard: $test_shard" >&2; exit 1 ;;
esac
compat_suites=${PIPELANG_NATIVE_COMPAT_SUITES:-protocol fundamentals iteration async-composition failure-cleanup}
runtime_selection=${PIPELANG_NATIVE_RUNTIME_SELECTION:-all}
set -f
for suite in $compat_suites; do
    case "$suite" in
        protocol|fundamentals|iteration|async-composition|failure-cleanup|none) ;;
        *) echo "Unknown native compatibility suite: $suite" >&2; exit 1 ;;
    esac
done
set +f
case "$runtime_selection" in
    all|none) ;;
    *) echo "Unknown native runtime selection: $runtime_selection" >&2; exit 1 ;;
esac
runtime_linkage=${PIPELANG_NATIVE_RUNTIME_LINKAGE-header-only}
case "$runtime_linkage" in
    header-only) ;;
    linked)
        if [ "$PIPELANG_NATIVE_PLATFORM" != linux ]; then
            echo 'Linked native workflow runtime is supported only on Linux' >&2
            exit 1
        fi
        ;;
    *) echo 'PIPELANG_NATIVE_RUNTIME_LINKAGE must be header-only or linked' >&2; exit 1 ;;
esac
if [ -n "${PIPELANG_NATIVE_TOOL_PATH:-}" ]; then
    PATH=$PIPELANG_NATIVE_TOOL_PATH
    export PATH
fi
: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the completed native-toolchain build proof}"
build=${PIPELANG_NATIVE_BUILD_DIRECTORY:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/build}
runner="$build/containedexec/pipelang-contained"
probe="$build/containedexec/pipelang-containment-probe"
test -x "$runner"
test -x "$probe"
if [ "${1:-}" != --inside ]; then
    if [ -z "${PIPELANG_NATIVE_CONTAINMENT_ADMISSION:-}" ] && [ -f "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/installed-containment/acceptance.json" ]; then
        PIPELANG_NATIVE_CONTAINMENT_ADMISSION="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/installed-containment/acceptance.json"
        PIPELANG_NATIVE_CONTAINMENT_ADMISSION_SHA256=$(sha256sum "$PIPELANG_NATIVE_CONTAINMENT_ADMISSION" | cut -d' ' -f1)
    fi
    if [ -n "${PIPELANG_NATIVE_CONTAINMENT_ADMISSION:-}" ]; then
        : "${PIPELANG_NATIVE_CONTAINMENT_ADMISSION_SHA256:?Pin the prior native containment acceptance receipt}"
        "$probe" --admit "$runner" "$PIPELANG_NATIVE_CONTAINMENT_ADMISSION" "$PIPELANG_NATIVE_CONTAINMENT_ADMISSION_SHA256"
    else
        "$probe" --suite "$runner" "${PIPELANG_NATIVE_CONTAINMENT_PROOF:-$PIPELANG_NATIVE_TOOLCHAIN_PROOF/native-containment}"
    fi
    : "${PIPELANG_NATIVE_COMPAT_PROOF:?Select a fresh compatibility test proof}"
    mkdir "$PIPELANG_NATIVE_COMPAT_PROOF"
    run_native_job "$runner" "$PIPELANG_NATIVE_COMPAT_PROOF/job" \
        --estate "$PIPELANG_NATIVE_COMPAT_PROOF" --timeout 7200 -- \
        /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
        PIPELANG_NATIVE_BUILD_DIRECTORY="$build" PIPELANG_NATIVE_COMPAT_PROOF="$PIPELANG_NATIVE_COMPAT_PROOF" \
        PIPELANG_NATIVE_COMPAT_SUITES="$compat_suites" \
        PIPELANG_NATIVE_RUNTIME_SELECTION="$runtime_selection" \
        PIPELANG_NATIVE_TEST_SHARD="$test_shard" \
        PIPELANG_NATIVE_RUNTIME_LINKAGE="$runtime_linkage" \
        PIPELANG_NATIVE_FIXTURE_SELECTION="${PIPELANG_NATIVE_FIXTURE_SELECTION-all}" \
        PIPELANG_CXX_RESOURCE_PROFILE="${PIPELANG_CXX_RESOURCE_PROFILE-system}" \
        PIPELANG_NATIVE_TOOL_PATH="${PIPELANG_NATIVE_TOOL_PATH:-}" sh "$0" --inside
    if [ "$PIPELANG_NATIVE_PLATFORM" = macos ] && [ "${GITHUB_ACTIONS:-}" = true ]; then
        timing_report="$PIPELANG_NATIVE_COMPAT_PROOF/native-test-timings.csv"
        "$PIPELANG_CMAKE" "-DPROOF=$PIPELANG_NATIVE_COMPAT_PROOF" "-DREPORT=$timing_report" \
            "-DPLATFORM=macOS-$(uname -m)" "-DSHARD=$test_shard" \
            -P "$platform_directory/native-test-timings.cmake"
        printf '%s\n' 'Native test timings BEGIN'
        cat "$timing_report"
        printf '%s\n' 'Native test timings END'
    fi
    exit
fi
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    : "${PIPELANG_MACOS_COORDINATOR:?Native workflow requires a macOS coordinator}"
else
    : "${CONTAINED_JOB_SLICE:?Tests require verified aggregate containment}"
fi
proof=$PIPELANG_NATIVE_COMPAT_PROOF
sdk="$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
expected=$(sha256sum "$manifest" | cut -d' ' -f1)
mkdir "$proof/units"
printf '%s\n' "$test_shard" > "$proof/test-shard.txt"
unit() {
    unit_with_deadline 900 "$@"
}
unit_with_deadline() {
    deadline=$1
    shift
    unit_name=$1
    shift
    prefix="$proof/units/$unit_name"
    # Linux unit execution transports only its declared environment.
    # Forward selection explicitly for SDK-owned nested CMake consumers too.
    set -- /usr/bin/env "PIPELANG_CXX_RESOURCE_PROFILE=${PIPELANG_CXX_RESOURCE_PROFILE-system}" "$@"
    case "$unit_name" in
        *-sanitizer-run)
            # LeakSanitizer refuses ptrace. These source-bound C++ fixtures do
            # not launch child executables; trace their unsanitized runs instead.
            ;;
        *) if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
            set -- /bin/sh "$platform_directory/../../../build/assets/scripts/trace-executions.sh" "$prefix.exec" "$@"
           fi ;;
    esac
    if "$runner" unit --output "$prefix" --estate "$proof" --timeout "$deadline" -- "$@" > "$prefix.launcher.log" 2>&1; then
        echo "$unit_name: passed"
        return
    fi
    report_native_test_timeout "$deadline" "$unit_name" "$prefix"
    tail -c 6000 "$prefix.output" >&2
    tail -c 3000 "$prefix.launcher.log" >&2
    exit 1
}
fixture_selection=${PIPELANG_NATIVE_FIXTURE_SELECTION-all}
set -f
set -- $fixture_selection
set +f
if [ "$#" -eq 0 ]; then
    echo 'Native fixture selection must not be empty' >&2
    exit 1
fi
for selected_fixture in "$@"; do
    case "$selected_fixture" in
        all)
            if [ "$#" -ne 1 ]; then
                echo 'Native fixture selection all must be used alone' >&2
                exit 1
            fi
            ;;
        semantics|synchronous-host|initialization-budget|list-reads|fundamentals|uint32|uint32-integer-only|iteration|async-composition|failure-cleanup|composition|parallel_source|collections_source|mixed|concurrent_source|synchronization_source|objects_source|objects_composition|interfaces_source|synchronous_host_objects|initialization_budget_objects|list_read_objects|uint32_objects|foundation|foundation_objects|byte_buffers|byte_buffer_objects|result_interface|result_propagation_worker|result_propagation|typed_host_errors|byte_buffer_iteration|generic_member_calls|static_methods_objects|static_methods_project|static_methods_compiled|var_inference_objects|var_inference_project|var_inference_compiled|bounded_calls_objects|bounded_calls_project|bounded_calls_compiled|bounded_calls_runtime|execution_segments_objects|execution_segments_project|execution_segments_compiled|execution_segments_di_project|execution_segments_di_compiled|execution_segments_runtime|member_bindings_objects|member_bindings_project|member_bindings_compiled|async_finally_source|async_finally_project|async_finally_compiled|async_finally_probe|async_finally_runtime|async_finally_storage_runtime|loop_flow_objects|loop_flow_project|loop_flow_compiled|testing_library|independent_tokens_source|independent_tokens_project|independent_tokens_compiled|independent_tokens_di_project|independent_tokens_di_compiled|empty_interfaces_objects|empty_interfaces_project|empty_interfaces_compiled|empty_interfaces_project_types|empty_interfaces_compiled_types|testing_async_library|json_library|native-numeric|project|compiled-project|class-inheritance|extended_collections|parallel_runtime|concurrent_runtime|synchronization_runtime|lazy_task_scope|synchronous_host_scope|initialization_budget_runtime|object_runtime|object_transaction) ;;
        *) echo "Unknown native fixture selection: $selected_fixture" >&2; exit 1 ;;
    esac
done
fixture_selection="$*"
printf '%s\n' "$fixture_selection" > "$proof/fixture-selection.txt"
executed_fixtures=''
unit sdk-verify-before "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$expected"
select_cxx_resource_profile "$sdk" "$proof"
printf '%s\n' "$runtime_linkage" > "$proof/runtime-linkage.txt"
linked_runtime_normal=''
linked_runtime_sanitizer=''
if [ "$runtime_linkage" = linked ]; then
    for linked_mode in normal sanitizer; do
        linked_output="$proof/linked-runtime-$linked_mode"
        unit "linked-runtime-$linked_mode-prepare" "$PIPELANG_CMAKE" \
            "-DSDK_PREFIX=$sdk" "-DOUTPUT_ROOT=$linked_output" \
            "-DCXX_COMPILER=$PIPELANG_CXX" "-DRESOURCE_PROFILE=$PIPELANG_CXX_RESOURCE_PROFILE" \
            "-DRUNTIME_MODE=$linked_mode" \
            -P "$platform_directory/../linked-runtime/prepare.cmake"
        IFS= read -r linked_archive < "$linked_output/archive-path.txt"
        case "$linked_archive" in
            "$linked_output"/*) ;;
            *) echo 'Linked runtime archive escaped its fresh proof directory' >&2; exit 1 ;;
        esac
        if [ ! -f "$linked_archive" ] || [ -L "$linked_archive" ]; then
            echo 'Linked runtime archive must be a regular file' >&2
            exit 1
        fi
        case "$linked_mode" in
            normal) linked_runtime_normal=$linked_archive ;;
            sanitizer) linked_runtime_sanitizer=$linked_archive ;;
        esac
    done
fi
compile_fixture() {
    compile_fixture_with_deadlines 900 900 "$@"
}
compile_fixture_with_linux_x64_deadlines() {
    if [ "$PIPELANG_NATIVE_PLATFORM" != linux ] || [ "$(uname -m)" != x86_64 ]; then
        shift 2
        compile_fixture "$@"
        return
    fi
    compile_fixture_with_deadlines "$@"
}
compile_fixture_with_deadlines() {
    if [ "$runtime_linkage" = linked ]; then
        shift 2
        compile_fixture_with_profile_deadlines 900 900 "$@"
    else
        compile_fixture_with_profile_deadlines "$@"
    fi
}
compile_fixture_with_profile_deadlines() {
    normal_deadline=$1
    sanitizer_deadline=$2
    shift 2
    name=$1
    source=$2
    generated=$3
    shift 3
    case " $fixture_selection " in
        *" all "*|*" $name "*) ;;
        *) return ;;
    esac
    executed_fixtures="$executed_fixtures $name"
    mkdir "$proof/$name-runtime"
    if [ "$runtime_linkage" = linked ]; then
        cxx_unit "$name-build" -std=c++20 -pthread -Wall -Wextra -Werror -O2 \
            -DPIPELANG_MODEL_LINKED_RUNTIME=1 -I"$sdk/include" -I"$generated" \
            "$source" "$@" "$linked_runtime_normal" -o "$proof/$name-runtime/test"
    else
        cxx_unit "$name-build" -std=c++20 -pthread -Wall -Wextra -Werror -O2 \
            -I"$sdk/include" -I"$generated" "$source" "$@" -o "$proof/$name-runtime/test"
    fi
    unit_with_deadline "$normal_deadline" "$name-run" "$proof/$name-runtime/test"
    if [ "$runtime_linkage" = linked ]; then
        cxx_unit "$name-sanitizer-build" -std=c++20 -pthread -Wall -Wextra -Werror -O1 -g1 \
            -fsanitize=address,undefined -fno-omit-frame-pointer -DPIPELANG_MODEL_LINKED_RUNTIME=1 \
            -I"$sdk/include" -I"$generated" "$source" "$@" "$linked_runtime_sanitizer" \
            -o "$proof/$name-runtime/test-sanitized"
    else
        cxx_unit "$name-sanitizer-build" -std=c++20 -pthread -Wall -Wextra -Werror -O1 -g1 \
            -fsanitize=address,undefined -fno-omit-frame-pointer -I"$sdk/include" -I"$generated" \
            "$source" "$@" -o "$proof/$name-runtime/test-sanitized"
    fi
    unit_with_deadline "$sanitizer_deadline" "$name-sanitizer-run" /usr/bin/env ASAN_OPTIONS=detect_leaks=$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0):halt_on_error=1 \
        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$proof/$name-runtime/test-sanitized"
}
case "$test_shard" in
    all|language)
        # shellcheck source=./native-tests-language.sh
        . "$platform_directory/native-tests-language.sh"
        ;;
esac
case "$test_shard" in
    all|extended)
        # shellcheck source=./native-tests-extended.sh
        . "$platform_directory/native-tests-extended.sh"
        ;;
esac
case "$test_shard" in
    all|projects)
        # shellcheck source=./native-tests-projects.sh
        . "$platform_directory/native-tests-projects.sh"
        ;;
esac
case "$test_shard" in
    all|compiler)
        # shellcheck source=./native-tests-compiler.sh
        . "$platform_directory/native-tests-compiler.sh"
        ;;
esac
case "$test_shard" in
    all|libraries-runtime)
        # shellcheck source=./native-tests-libraries-runtime.sh
        . "$platform_directory/native-tests-libraries-runtime.sh"
        ;;
esac
if [ "$fixture_selection" != all ]; then
    for selected_fixture in $fixture_selection; do
        case " $executed_fixtures " in
            *" $selected_fixture "*) ;;
            *) echo "Selected fixture unavailable in selected suites: $selected_fixture" >&2; exit 1 ;;
        esac
    done
fi
unit sdk-verify-after "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$expected"
for trace in "$proof"/units/*.exec; do
    test -f "$trace" || continue
    name=$(basename "$trace" .exec)
    "$runner" unit --output "$proof/units/$name-exec-audit" --estate "$proof" --timeout 60 -- \
        "$sdk/bin/pipelang-sdk-tool" audit-exec --trace "$trace" --output "$trace.audit.json" \
        > "$proof/units/$name-exec-audit.launcher.log" 2>&1
done
