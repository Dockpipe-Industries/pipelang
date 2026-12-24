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
        di_compiler=$PIPELANG_CXX
        di_resources=$PIPELANG_CXX_RESOURCE_PROFILE
        if [ "$profile" = header ]; then
            di_mode=HEADER_ONLY
        elif [ "$profile" = sanitizer ]; then
            di_instrument=ON
            if [ "$PIPELANG_NATIVE_PLATFORM" = linux ] && [ "$(uname -m)" = aarch64 ]; then
                # Keep the normal GNU builds. Use compiler-rt for this sanitizer
                # profile under the same four-second deadline as other hosts.
                di_compiler=/usr/bin/clang++-18
                di_resources=system
                unit "$suite-sanitizer-compiler" "$di_compiler" --version
            fi
        fi
        unit "$suite-$profile-configure" "$PIPELANG_CMAKE" -S "$di_source" -B "$di_build" \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$sdk" -DCMAKE_CXX_COMPILER="$di_compiler" \
            -DPipeLangModel_CXX_RESOURCE_PROFILE="$di_resources" \
            -DDI_EXPECTED_SDK_MANIFEST_SHA256="$expected" -DDI_MODEL_COMPILATION="$di_mode" \
            -DDI_ENABLE_SANITIZERS="$di_instrument"
        unit "$suite-$profile-build" "$PIPELANG_CMAKE" --build "$di_build" --parallel 1
        for consumer in $di_consumers; do
            di_program="$di_build/pipelang-$suite-$consumer"
            if [ "$profile" = sanitizer ]; then
                unit_with_deadline 4 "$suite-$consumer-sanitizer-run" /usr/bin/env \
                    ASAN_OPTIONS=detect_leaks="$([ "$PIPELANG_NATIVE_PLATFORM" = linux ] && echo 1 || echo 0)":halt_on_error=1 \
                    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 "$di_program"
            else
                unit_with_deadline 2 "$suite-$consumer-$profile-run" "$di_program"
            fi
        done
    done
    executed_fixtures="$executed_fixtures $suite"
done
