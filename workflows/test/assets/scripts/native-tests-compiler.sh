# shellcheck shell=sh
compiler_platform="$PIPELANG_NATIVE_PLATFORM/$(uname -m)"
compile_compiler_fixture() {
    compiler_sanitizer_deadline=3
    case "$compiler_platform/$1" in
        linux/aarch64/class-inheritance) compiler_sanitizer_deadline=25 ;;
        linux/aarch64/execution_segments_di_*) compiler_sanitizer_deadline=6 ;;
        linux/x86_64/class-inheritance|macos/x86_64/class-inheritance) compiler_sanitizer_deadline=5 ;;
        linux/x86_64/*|linux/aarch64/*|macos/x86_64/*|macos/arm64/*) ;;
        *) compile_fixture "$@"; return ;;
    esac
    compile_fixture_with_deadlines 2 "$compiler_sanitizer_deadline" "$@"
}
compile_fixture_with_linux_x64_or_macos_arm64_deadlines() {
    case "$compiler_platform" in
        linux/x86_64|macos/arm64) compile_compiler_fixture "$@" ;;
        *) compile_fixture "$@" ;;
    esac
}
compiler_test_unit() {
    case "$compiler_platform" in
        linux/x86_64|linux/aarch64|macos/x86_64|macos/arm64) unit_with_deadline "$@" ;;
        *)
            shift
            unit "$@"
            ;;
    esac
}

case "$test_shard" in
    all|compiler|compiler-models)
        # shellcheck source=./native-tests-compiler-models.sh
        . "$platform_directory/native-tests-compiler-models.sh"
        ;;
esac

case "$test_shard" in
    all|compiler|compiler-async)
        # shellcheck source=./native-tests-compiler-async.sh
        . "$platform_directory/native-tests-compiler-async.sh"
        ;;
esac

case "$test_shard" in
    all|compiler|compiler-flow)
        # shellcheck source=./native-tests-compiler-flow.sh
        . "$platform_directory/native-tests-compiler-flow.sh"
        ;;
esac
