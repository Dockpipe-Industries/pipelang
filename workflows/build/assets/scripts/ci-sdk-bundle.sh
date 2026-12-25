#!/usr/bin/env sh
set -eu

: "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the native toolchain proof}"
: "${PIPELANG_CI_SDK_ARCHIVE:?Select the SDK archive path}"

case "${1:-}" in
    create)
        cd "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
        # Keep the SDK and test executables. CMake caches, objects and
        # runner-local containment receipts stay on the build host.
        tar -czf "$PIPELANG_CI_SDK_ARCHIVE" sdk \
            build/containedexec/pipelang-contained \
            build/containedexec/pipelang-containment-probe \
            build/compiler-benchmark/pipelang-compiler-benchmark \
            build/legacy-compiler/pipelang-diagnostic-tests \
            build/legacy-compiler/pipelang-legacy-compiler-tests \
            build/legacy-compiler/pipelang-materialize-tests \
            build/legacy-compiler/pipelang-operation-tests \
            build/model-compiler/pipelang-async-finally-compiler-tests \
            build/model-compiler/pipelang-async-finally-scaling-compiler-tests \
            build/model-compiler/pipelang-async-finally-storage-tests \
            build/model-compiler/pipelang-bounded-calls-compiler-tests \
            build/model-compiler/pipelang-class-inheritance-compiler-tests \
            build/model-compiler/pipelang-compiler-intelligence-tests \
            build/model-compiler/pipelang-empty-source-interface-compiler-tests \
            build/model-compiler/pipelang-execution-segments-compiler-tests \
            build/model-compiler/pipelang-generic-member-compiler-tests \
            build/model-compiler/pipelang-independent-tokens-compiler-tests \
            build/model-compiler/pipelang-loop-flow-compiler-tests \
            build/model-compiler/pipelang-member-bindings-compiler-tests \
            build/model-compiler/pipelang-source-formatting-tests \
            build/model-compiler/pipelang-var-inference-compiler-tests \
            build/scalar-compiler/pipelang-scalar-tests \
            build/sdk-tools/pipelang-extended-tests \
            build/sdk-tools/pipelang-model-compat-tests \
            build/sdk-tools/pipelang-package-tests \
            build/sdk-tools/pipelang-sdk-tool-tests
        ;;
    restore)
        : "${PIPELANG_CI_SDK_SHA256:?Pin the SDK archive SHA-256}"
        : "${RUNNER_TEMP:?Select the Actions job temp directory}"
        case "$RUNNER_TEMP" in
            /*) ;;
            *) echo "The Actions job temp directory must be absolute" >&2; exit 1 ;;
        esac
        if [ "$PIPELANG_CI_SDK_ARCHIVE" != "${RUNNER_TEMP%/}/native-sdk.tar.gz" ] ||
            [ -L "$PIPELANG_CI_SDK_ARCHIVE" ]; then
            echo "Native SDK restore requires the local job archive" >&2
            exit 1
        fi
        archive_digest=$(cmake -E sha256sum "$PIPELANG_CI_SDK_ARCHIVE")
        if [ "${archive_digest%% *}" != "$PIPELANG_CI_SDK_SHA256" ]; then
            echo 'Native SDK archive checksum differs from the build output' >&2
            exit 1
        fi
        mkdir "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
        tar -xzf "$PIPELANG_CI_SDK_ARCHIVE" -C "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
        printf 'CI SDK archive and extracted proof (allocated KiB):\n'
        du -sk "$PIPELANG_CI_SDK_ARCHIVE" "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
        rm -- "$PIPELANG_CI_SDK_ARCHIVE"
        printf 'CI disk after SDK archive cleanup:\n'
        df -Pk "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"
        ;;
    *)
        echo 'Usage: ci-sdk-bundle.sh create|restore' >&2
        exit 1
        ;;
esac
