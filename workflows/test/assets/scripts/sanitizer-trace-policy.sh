# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
linux_asan_options() {
    # The scope churn test makes over 200,000 allocations. Bound allocation
    # histories only for this ARM64 binary, retaining error stacks and LSan.
    if [ "$1" = "$proof/di-sanitizer/pipelang-di-integration" ] && [ "$(uname -m)" = aarch64 ]; then
        echo 'detect_leaks=1:halt_on_error=1:fast_unwind_on_malloc=1:malloc_context_size=4'
    else
        echo 'detect_leaks=1:halt_on_error=1'
    fi
}

# LeakSanitizer must run without ptrace. Admit only a direct fixture binary
# from this proof with leak and undefined-behavior failures enabled.
require_sanitizer_command() {
    if [ "$#" -lt 4 ] || [ "$1" != /usr/bin/env ] ||
        [ "$2" != "ASAN_OPTIONS=$(linux_asan_options "$4")" ] ||
        [ "$3" != UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ]; then
        echo 'Unexpected untraced sanitizer command or policy' >&2
        return 1
    fi
    case "$4" in
        "$proof"/*) ;;
        *) echo 'Sanitizer executable is outside this proof' >&2; return 1 ;;
    esac
    if [ ! -f "$4" ] || [ ! -x "$4" ] || [ -L "$4" ]; then
        echo 'Expected a regular sanitizer executable' >&2
        return 1
    fi
    case "$(realpath -e -- "$4")" in
        "$proof"/*) ;;
        *) echo 'Sanitizer path redirects outside this proof' >&2; return 1 ;;
    esac
}
