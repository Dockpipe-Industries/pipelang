# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
for profile in debug release; do
    compile_lease "$assets/ErrorObservation.pipe" ErrorObservation observe_error "$profile" "$work/errno-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread \
        "$assets/TemporaryErrorObservationTest.cpp" "$work/errno-$profile.o" -o "$work/errno-$profile"
    env -i "$work/errno-$profile"
    printf 'Thread-local errno observation passed in %s\n' "$profile"
done
reject_errno() {
    local name=$1 expression=$2
    sed "$expression" "$assets/ErrorObservation.pipe" > "$work/$name.pipe"
    if compile_lease "$work/$name.pipe" ErrorObservation observe_error debug "$work/$name.o" \
        > "$work/$name.log" 2>&1; then
        printf 'Unexpected errno observation admission for %s\n' "$name" >&2
        exit 1
    fi
    grep -F 'readErrno requires errno.h and no arguments' "$work/$name.log"
    test ! -e "$work/$name.o"
}
reject_errno missing-errno-header '/include "errno.h";/d'
reject_errno errno-with-input 's/readErrno()/readErrno(status)/'
