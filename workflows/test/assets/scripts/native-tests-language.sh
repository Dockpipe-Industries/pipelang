# shellcheck shell=sh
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
            compile_fixture_with_deadlines 2 3 semantics tests/native-models/semantics.cpp "$proof/protocol"
            compile_fixture_with_deadlines 2 3 synchronous-host tests/native-models/synchronous_host.cpp "$proof/protocol"
            compile_fixture_with_deadlines 2 3 initialization-budget tests/native-models/initialization_budget.cpp "$proof/protocol"
            compile_fixture_with_deadlines 2 3 list-reads tests/native-models/list_reads.cpp "$proof/protocol"
            ;;
        fundamentals)
            compile_fixture_with_deadlines 2 3 fundamentals tests/native-models/fundamentals.cpp "$proof/fundamentals"
            compile_fixture_with_deadlines 2 3 uint32 tests/native-models/uint32.cpp "$proof/fundamentals"
            compile_fixture_with_deadlines 2 3 uint32-integer-only tests/native-models/uint32_integer_only.cpp "$proof/fundamentals"
            cxx_unit uint32-integer-fast-build -std=c++20 -pthread -Wall -Wextra -Werror -O2 -ffast-math \
                -I"$sdk/include" -I"$proof/fundamentals" tests/native-models/uint32_integer_only.cpp -o "$proof/uint32-integer-fast"
            linux_x64_test_unit 2 uint32-integer-fast-run "$proof/uint32-integer-fast"
            unit numeric-guards "$build/sdk-tools/pipelang-extended-tests" \
                --numeric-guard "$sdk" "$proof/fundamentals/NumericDefaults.hpp"
            ;;

        iteration) compile_fixture_with_deadlines 2 3 iteration tests/native-models/iteration-tests.cpp "$proof/iteration" ;;
        async-composition) compile_fixture_with_deadlines 2 3 async-composition tests/native-models/async-composition.cpp "$proof/async-composition" ;;
        failure-cleanup) compile_fixture_with_deadlines 2 3 failure-cleanup tests/native-models/failure-cleanup.cpp "$proof/failure-cleanup" ;;
    esac
done
