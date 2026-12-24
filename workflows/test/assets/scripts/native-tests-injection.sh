# shellcheck shell=sh
# Each consumer is a separate contained execution against the installed SDK.
for suite in di lifecycle; do
    case " $fixture_selection " in
        *" all "*|*" $suite "*) ;;
        *) continue ;;
    esac
    di_source=tests/native-di
    di_consumers='integration concurrency shadow'
    if [ "$suite" = lifecycle ]; then
        di_source=tests/native-di/lifecycle
        di_consumers='integration async hostile'
    fi
    for profile in header compiled sanitizer; do
        di_build="$proof/$suite-$profile"
        di_mode=COMPILED
        di_instrument=OFF
        if [ "$profile" = header ]; then
            di_mode=HEADER_ONLY
        elif [ "$profile" = sanitizer ]; then
            di_instrument=ON
        fi
        unit "$suite-$profile-configure" "$PIPELANG_CMAKE" -S "$di_source" -B "$di_build" \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_CXX_COMPILER="$PIPELANG_CXX" \
            -DPipeLangModel_CXX_RESOURCE_PROFILE="$PIPELANG_CXX_RESOURCE_PROFILE" \
            -DDI_EXPECTED_SDK_MANIFEST_SHA256="$expected" -DDI_MODEL_COMPILATION="$di_mode" \
            -DDI_ENABLE_SANITIZERS="$di_instrument"
        unit "$suite-$profile-build" "$PIPELANG_CMAKE" --build "$di_build" --parallel 1
        for consumer in $di_consumers; do
            di_program="$di_build/pipelang-$suite-$consumer"
            if [ "$profile" = sanitizer ]; then
                asan_options=detect_leaks=0:halt_on_error=1
                if [ "$PIPELANG_NATIVE_PLATFORM" = linux ]; then
                    asan_options=detect_leaks=1:halt_on_error=1
                    if [ "$suite-$consumer" = di-integration ] && [ "$(uname -m)" = aarch64 ]; then
                        # The scope churn test makes over 200,000 allocations. Bound
                        # allocation trace depth while retaining error stacks and LSan.
                        asan_options="$asan_options:fast_unwind_on_malloc=1:malloc_context_size=4"
                    fi
                fi
                unit_with_deadline 4 "$suite-$consumer-sanitizer-run" /usr/bin/env \
                    ASAN_OPTIONS="$asan_options" \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$di_program"
            else
                unit_with_deadline 2 "$suite-$consumer-$profile-run" "$di_program"
            fi
        done
    done
    executed_fixtures="$executed_fixtures $suite"
done
