# shellcheck shell=sh
# Trace compilation normally. LSan's deliberate leak check must run outside
# ptrace, with a fixed driver that only starts the instrumented executable.
controls="$proof/sanitizer-controls"
mkdir "$controls"
if [ "$PIPELANG_NATIVE_PLATFORM" = macos ]; then
    cxx_unit heap-lifetime-build -std=c++20 -Wall -Wextra -Werror -O0 \
        "$platform_directory/../sanitizers/HeapLifetime.cpp" -o "$controls/heap-lifetime"
fi
set -- -std=c++20 -Wall -Wextra -Werror -O0 -fno-omit-frame-pointer -fsanitize=address,undefined
if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
    set -- "$@" -no-pie
fi
cxx_unit diagnostics-build "$@" \
    "$platform_directory/../sanitizers/Controls.cpp" -o "$controls/controls"
"$runner" unit --output "$proof/units/diagnostics-check" --estate "$proof" --timeout 60 -- \
    "$PIPELANG_CMAKE" "-DWORK=$controls" -DSANITIZERS=address,undefined \
    -P "$platform_directory/sanitizer-controls.cmake" > "$proof/units/diagnostics-check.launcher.log" 2>&1 || {
        tail -c 6000 "$proof/units/diagnostics-check.output" >&2
        exit 1
    }
for control in seeded publication; do
    race_source=workflows/native.debug/assets/ThreadSanitizerControl.cpp
    if [ "$control" = publication ]; then
        race_source=tests/native-models/ContextPublicationTests.cpp
    fi
    set -- -std=c++20 -pthread -O1 -g1 -fsanitize=thread -fno-omit-frame-pointer -I"$sdk/include"
    if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
        # The older libtsan.so.0 misreports timed condition-variable waits.
        cxx_unit "$control-instrument" "$@" -fno-pie -c "$race_source" -o "$controls/$control.o"
        cxx_unit "$control-link" -no-pie -pthread "$controls/$control.o" -l:libtsan.so.2 -o "$controls/$control"
    else
        cxx_unit "$control-build" "$@" "$race_source" -o "$controls/$control"
    fi
done
unit_with_deadline 65 race-controls "$PIPELANG_CMAKE" "-DWORK=$controls" -P "$platform_directory/race-controls.cmake"
cat "$controls/coverage.txt"
language_platform="$PIPELANG_NATIVE_PLATFORM/$(uname -m)"
language_normal_deadline=900
case "$language_platform" in
    linux/x86_64|linux/aarch64|macos/x86_64|macos/arm64) language_normal_deadline=2 ;;
esac
compile_language_fixture() {
    language_sanitizer_deadline=900
    if [ "$language_normal_deadline" -ne 900 ]; then
        language_sanitizer_deadline=3
    fi
    case "$language_platform/$1" in
        linux/aarch64/fundamentals) language_sanitizer_deadline=20 ;;
        linux/aarch64/uint32) language_sanitizer_deadline=120 ;;
        macos/x86_64/uint32) language_sanitizer_deadline=5 ;;
    esac
    compile_fixture_with_deadlines "$language_normal_deadline" "$language_sanitizer_deadline" "$@"
}

unit cxx-resource-profile-contracts "$PIPELANG_CMAKE" \
    "-DSDK_PREFIX=$sdk" "-DSOURCE_ROOT=$PWD" \
    "-DOUTPUT_ROOT=$proof/compile-resource-profile-contracts" \
    "-DCXX_COMPILER=$PIPELANG_CXX" '-DGENERATOR=Unix Makefiles' \
    -P "$PWD/tests/compile-resource-profile/Contracts.cmake"
oracle="$build/sdk-tools/pipelang-model-compat-tests"
for suite in $compat_suites; do
    if [ "$suite" = none ]; then
        continue
    fi
    unit "$suite-generate" "$oracle" --suite "$suite" --compiler "$sdk/bin/pipelang-modelc" --source-root "$PWD" --output "$proof/$suite"
done
for suite in $compat_suites; do
    case "$suite" in
        protocol)
            compile_language_fixture semantics tests/native-models/semantics.cpp "$proof/protocol"
            compile_language_fixture synchronous-host tests/native-models/synchronous_host.cpp "$proof/protocol"
            compile_language_fixture initialization-budget tests/native-models/initialization_budget.cpp "$proof/protocol"
            compile_language_fixture list-reads tests/native-models/list_reads.cpp "$proof/protocol"
            ;;
        fundamentals)
            compile_language_fixture fundamentals tests/native-models/fundamentals.cpp "$proof/fundamentals"
            compile_language_fixture uint32 tests/native-models/uint32.cpp "$proof/fundamentals"
            compile_language_fixture uint32-integer-only tests/native-models/uint32_integer_only.cpp "$proof/fundamentals"
            cxx_unit uint32-integer-fast-build -std=c++20 -pthread -Wall -Wextra -Werror -O2 -ffast-math \
                -I"$sdk/include" -I"$proof/fundamentals" tests/native-models/uint32_integer_only.cpp -o "$proof/uint32-integer-fast"
            unit_with_deadline "$language_normal_deadline" uint32-integer-fast-run "$proof/uint32-integer-fast"
            unit numeric-guards "$build/sdk-tools/pipelang-extended-tests" \
                --numeric-guard "$sdk" "$proof/fundamentals/NumericDefaults.hpp"
            ;;

        iteration) compile_language_fixture iteration tests/native-models/iteration-tests.cpp "$proof/iteration" ;;
        async-composition) compile_language_fixture async-composition tests/native-models/async-composition.cpp "$proof/async-composition" ;;
        failure-cleanup) compile_language_fixture failure-cleanup tests/native-models/failure-cleanup.cpp "$proof/failure-cleanup" ;;
    esac
done
