# shellcheck shell=sh
unit cxx-resource-profile-contracts "$PIPELANG_CMAKE" \
    "-DSDK_PREFIX=$sdk" "-DSOURCE_ROOT=$PWD" \
    "-DOUTPUT_ROOT=$proof/compile-resource-profile-contracts" \
    "-DCXX_COMPILER=$PIPELANG_CXX" '-DGENERATOR=Unix Makefiles' \
    -P "$PWD/tests/compile-resource-profile/Contracts.cmake"
oracle="$build/sdk-tools/pipelang-model-compat-tests"
for suite in $PIPELANG_NATIVE_COMPAT_SUITES; do
    case "$suite" in
        protocol|fundamentals|iteration|async-composition|failure-cleanup) ;;
        none) continue ;;
        *) echo 'Unknown native compatibility suite' >&2; exit 1 ;;
    esac
    unit "$suite-generate" "$oracle" --suite "$suite" --compiler "$sdk/bin/pipelang-modelc" --source-root "$PWD" --output "$proof/$suite"
done
for suite in $PIPELANG_NATIVE_COMPAT_SUITES; do
    case "$suite" in
        protocol)
            compile_fixture semantics tests/native-models/semantics.cpp "$proof/protocol"
            compile_fixture synchronous-host tests/native-models/synchronous_host.cpp "$proof/protocol"
            compile_fixture initialization-budget tests/native-models/initialization_budget.cpp "$proof/protocol"
            compile_fixture list-reads tests/native-models/list_reads.cpp "$proof/protocol"
            ;;
        fundamentals)
            compile_fixture fundamentals tests/native-models/fundamentals.cpp "$proof/fundamentals"
            compile_fixture uint32 tests/native-models/uint32.cpp "$proof/fundamentals"
            compile_fixture uint32-integer-only tests/native-models/uint32_integer_only.cpp "$proof/fundamentals"
            cxx_unit uint32-integer-fast-build -std=c++20 -pthread -Wall -Wextra -Werror -O2 -ffast-math \
                -I"$sdk/include" -I"$proof/fundamentals" tests/native-models/uint32_integer_only.cpp -o "$proof/uint32-integer-fast"
            unit uint32-integer-fast-run "$proof/uint32-integer-fast"
            ;;

        iteration) compile_fixture iteration tests/native-models/iteration-tests.cpp "$proof/iteration" ;;
        async-composition) compile_fixture async-composition tests/native-models/async-composition.cpp "$proof/async-composition" ;;
        failure-cleanup) compile_fixture failure-cleanup tests/native-models/failure-cleanup.cpp "$proof/failure-cleanup" ;;
    esac
done
case " $PIPELANG_NATIVE_COMPAT_SUITES " in
    *" fundamentals "*) unit numeric-guards "$build/sdk-tools/pipelang-extended-tests" --numeric-guard "$sdk" "$proof/fundamentals/NumericDefaults.hpp" ;;
esac
