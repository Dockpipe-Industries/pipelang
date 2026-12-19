#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../borrowed-output" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
compile_borrowed() {
    "$compiler" --source "$1" --entry "NativeProof.BorrowedOutput.$2.Run" \
        --target linux-x64 --profile "$3" --output "$4" --c-interop-symbol "borrowed_$2" \
        --c-interop-cxx "$cxx" --c-interop-include "$assets" --c-interop-include "$sdk/include"
}
for profile in debug release; do
    for entry in Start Frame Status Stop; do
        compile_borrowed "$assets/$entry.pipe" "$entry" "$profile" "$work/$entry.o"
    done
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -UNDEBUG \
        -I"$sdk/include" -I"$assets" "$assets/TemporaryBorrowedOutputTest.cpp" \
        "$work/Start.o" "$work/Frame.o" "$work/Status.o" "$work/Stop.o" -o "$work/test-$profile"
    env -i "$work/test-$profile"
    printf 'Borrowed output lifetime, null refusal, rollback and stale parent passed (%s).\n' "$profile"
done
reject_borrowed() {
    local name=$1 expected=$2 mutation=$3 entry=${4:-Frame}
    local stem="$work/refuse-$name"
    sed "$mutation" "$assets/$entry.pipe" > "$stem.pipe"
    if compile_borrowed "$stem.pipe" "$entry" debug "$stem.o" > "$stem.log" 2>&1; then
        printf 'Unexpected borrowed output acceptance for %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}
reject_borrowed nonnull 'borrowed output slots must start null' 's/child = null/child = 0/'
reject_borrowed raw-parent 'live lease parent' \
    's/Lease<OpenBorrowParent> lease/Ptr<BorrowParent> parent/;s/lease.Owner/parent/'
reject_borrowed premature 'C argument type mismatch' \
    '/GetBorrowChild(lease.Owner/i\        code = InspectBorrowChild(child);'
reject_borrowed reused 'unused local slot' \
    '/GetBorrowChild(lease.Owner/a\        GetBorrowChild(lease.Owner, toCUInt(0), toCUInt(0), child);'
reject_borrowed retirement 'C argument type mismatch' \
    '/code = InspectBorrowChild/i\        endLease(lease);'
reject_borrowed scalar-escape 'native references and borrows cannot escape' \
    's/return 0;/return child;/'
reject_borrowed owned-slot 'invalid or duplicate C parameter child' \
    's/BorrowedOut<Ptr<BorrowChild>>/OwnedOut<Ptr<BorrowChild>>/g'
reject_borrowed nonvoid 'invalid or duplicate C parameter child' \
    's/void GetBorrowChild/cint GetBorrowChild/'
reject_borrowed wrong-output 'C signature mismatch for GetBorrowChild' \
    's/BorrowedOut<Ptr<BorrowChild>>/BorrowedOut<Ptr<BorrowParent>>/g;s/InspectBorrowChild(Ptr<BorrowChild> child)/InspectBorrowChild(Ptr<BorrowParent> child)/'
reject_borrowed mutable-parent 'invalid or duplicate C parameter parent' \
    's/GetBorrowChild(Ptr<BorrowParent> parent/GetBorrowChild(Ref<BorrowParent> parent/'
reject_borrowed no-scalar-input 'invalid or duplicate C parameter child' \
    's/cuint family, cuint index/Ptr<BorrowChild> family, cuint index/'
reject_borrowed missing-count 'count-bound request record' '/request[.]count[.]SetOutputCount(child)/d' Status
reject_borrowed duplicate-count 'exactly one count binding' \
    '/request[.]count[.]SetOutputCount(child)/a\        request.count.SetOutputCount(child);' Status
reject_borrowed wrong-record 'count-bound request record' \
    '/cint status =/i\        BorrowRequest other = zeroed();
    s/addressOf(request)/addressOf(other)/' Status
reject_borrowed ignored-status 'exact local initializer' \
    's/cint status = RequestBorrowChild/RequestBorrowChild/' Status
reject_borrowed reused-status 'unused local slot' \
    '/cint status =/a\        cint repeated = RequestBorrowChild(lease.Owner, addressOf(request), child);' Status
printf 'Borrowed output admission controls passed.\n'
