#!/usr/bin/env bash
set -euo pipefail
root=$1
profile=$2
phase=$3
proof=$root/proof
sdk=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the installed proof}/sdk
runner=$sdk/bin/pipelang-contained
source=$root/source
build=$proof/build
if [[ ${4:-} == inside ]]; then
    : "${CONTAINED_JOB_SLICE:?Missing verified job}"
    unit() {
        local name=$1
        shift
        "$runner" unit --output "$proof/units/$phase-$name" --estate "$root" --timeout 90 -- \
            /usr/bin/env TMPDIR="$root/temp" XDG_CACHE_HOME="$root/cache" "$@"
    }
    if [[ $phase == clean || $phase == interrupted || $phase == rebuild ]]; then
        options=(-DCMAKE_BUILD_TYPE=Release)
        if [[ $profile == byte-stream ]]; then
            options+=("-DPIPELANG_STREAM_TEST_SDK=$sdk")
        else
            package=$sdk/lib/cmake/PipeLangModel
            test -f "$package/PipeLangModelConfig.cmake"
            options+=("-DPipeLangModel_DIR:PATH=$package")
        fi
        if [[ $phase == interrupted ]]; then
            options+=("-DCMAKE_CXX_COMPILER_LAUNCHER=/bin/bash;$PWD/workflows/disk/assets/scripts/interrupt.sh;$proof")
        fi
        unit configure /usr/bin/cmake -S "$source" -B "$build" "${options[@]}"
    fi
    if [[ $profile == headless ]]; then
        grep -Fxq "PipeLangModel_DIR:PATH=$sdk/lib/cmake/PipeLangModel" "$build/CMakeCache.txt"
    fi
    unit compile /usr/bin/cmake --build "$build" --parallel 1
    if [[ $profile == headless ]]; then
        unit run "$build/pipelang-headless-consumer"
        unit constants "$build/pipelang-constants-leaf-consumer"
    else
        unit run "$build/installed-byte-stream" "$proof/$phase-fixture"
    fi
    exit 0
fi

mkdir -p "$proof/units"
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
case "$phase" in
    clean|interrupted)
        if [[ $profile == headless ]]; then
            cp -R tests/sdk-headless-consumer "$source"
        else
            cp -R tests/installed-byte-stream "$source"
        fi
        # Keep both branch tips inside an isolated fixture repository.
        (
            cd "$source"
            git init -q --template= --initial-branch=base
            git config user.name Fixture
            git config user.email fixture@example.invalid
            git add .
            git commit -qm Base
            git switch -qc alternate
            if [[ $profile == headless ]]; then
                sed -i 's/PartId = 7u/PartId = 8u/' ContactModel.pipe
                sed -i 's/7U/8U/' constants.cpp main.cpp
            else
                sed -i 's/bodyBytes = 10 /bodyBytes = 11 /; s/10 MiB/11 MiB/' Entry.cpp
            fi
            git commit -qam Alternate
            git switch -q base
        )
        ;;
    switch) git -C "$source" switch -q alternate ;;
    return) git -C "$source" switch -q base ;;
esac
"$runner" job --output "$proof/$phase" --estate "$root" --timeout 420 -- \
    /usr/bin/env PIPELANG_NATIVE_TOOLCHAIN_PROOF="$PIPELANG_NATIVE_TOOLCHAIN_PROOF" \
    /bin/bash "$0" "$root" "$profile" "$phase" inside > "$proof/$phase.launcher.log"
