#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
proof=$3
assets=$(cd "$(dirname "$0")/.." && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
source="$assets/PointerSample.pipe"
work="$proof/results"
mkdir "$work"

symbols=(XGrabPointer XUngrabPointer XGetEventData XFreeEventData)
wrap_flags=()
for symbol in "${symbols[@]}"; do
    wrap_flags+=("-Wl,--wrap=$symbol")
done

compile() {
    "$compiler" --source "$1" --entry NativeProof.X11.PointerSample.Run --target linux-x64 \
        --c-interop-cxx "$cxx" --c-interop-symbol x11_pointer_sample --c-interop-include "$assets" \
        --profile "$2" --output "$3"
}

link() {
    local profile=$3
    "$cxx" -pie -pthread "${wrap_flags[@]}" "$work/fixture.o" "$1" \
        "$work/capture-start-$profile.o" "$work/capture-frame-$profile.o" -o "$2"
}

compile_lease() {
    "$compiler" --source "$1" --entry "NativeProof.X11.$2.Run" --target linux-x64 \
        --c-interop-cxx "$cxx" --c-interop-symbol "$3" --c-interop-include "$sdk/include" \
        --c-interop-include "$assets" --profile "$4" --output "$5"
}

"$cxx" -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -pthread -fPIE \
    -I "$assets" -I "$sdk/include" -c "$assets/PointerSample.cpp" -o "$work/fixture.o"
for profile in debug release; do
    stem="$work/pointer-sample-$profile"
    compile "$source" "$profile" "$stem.o"
    compile_lease "$assets/CaptureStart.pipe" CaptureStart x11_capture_start "$profile" "$work/capture-start-$profile.o"
    compile_lease "$assets/CaptureFrame.pipe" CaptureFrame x11_capture_frame "$profile" "$work/capture-frame-$profile.o"
    nm -u "$stem.o" > "$stem.imports"
    for symbol in "${symbols[@]}"; do
        grep -Ex "[[:space:]]+U $symbol" "$stem.imports"
    done
    link "$stem.o" "$stem" "$profile"
    env -i "$stem"
done

# This link uses the actual Xlib library and the same objects. The call
# uses invalid storage and therefore performs no display I/O.
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$assets" \
    "$assets/SystemLink.cpp" "$work/pointer-sample-release.o" "$work/capture-start-release.o" \
    "$work/capture-frame-release.o" -lX11 -o "$work/system-link"
env -i "$work/system-link"

# glibc declares getpid noexcept in C++. Include an unused constant in the
# same source to exercise warning-as-error builds with Clang.
header_controls="$work/header-controls.pipe"
sed -e '/    opaque Display;/i\    include "unistd.h";' \
    -e '/    constant cint False;/a\    constant cint True;' \
    -e '/    cint ProofIsCancelled/a\    cint getpid();' \
    "$source" > "$header_controls"
compile "$header_controls" release "$work/header-controls.o"

check_refusal() {
    local label=$1 pattern=$2 rewrite=$3 input=${4:-$source}
    local target="$work/refused-$label.o"
    sed "$rewrite" "$input" > "$work/$label.pipe"
    if compile "$work/$label.pipe" release "$target" > "$work/$label.log" 2>&1; then
        printf 'Unexpectedly compiled %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$pattern" "$work/$label.log"
    test ! -e "$target"
}

check_refusal wrong-size 'C layout mismatch for XEvent' 's/layout XEvent(192, 8)/layout XEvent(184, 8)/'
check_refusal wrong-field 'C layout mismatch for XGenericEventCookie.data' 's/data = 48/data = 40/'
check_refusal wrong-signature 'C signature mismatch for XUngrabPointer' 's/release cint XUngrabPointer(Ptr<Display> display, culong time)/release cint XUngrabPointer(Ptr<Display> display, cint time)/;s/XUngrabPointer(display, CurrentTime)/XUngrabPointer(display, 0)/'
check_refusal wrong-noexcept-signature 'C signature mismatch for getpid' \
    's/cint getpid()/cuint getpid()/' "$header_controls"
check_refusal wrong-argument 'C argument type mismatch for XGrabPointer' 's/(display, window, False, PointerMotionMask/(display, window, False, 0/'
check_refusal wrong-storage 'C argument type mismatch for XGetEventData' 's/XGetEventData(display, addressOf(event.xcookie))/XGetEventData(display, addressOf(event))/'
check_refusal wrong-owner-release 'finally must release the same native owner and storage' \
    's/Ref<ProofMotion> sample)/Ref<ProofMotion> sample, Ptr<Display> other)/;s/XFreeEventData(display, addressOf(event.xcookie));/XFreeEventData(other, addressOf(event.xcookie));/'
check_refusal owner-write 'assignment requires writable scalar storage' \
    's/borrow (XIRawEvent raw = event.xcookie.data)/event.xcookie.evtype = XI_RawMotion; borrow (XIRawEvent raw = event.xcookie.data)/'
check_refusal wrong-release 'acquisition and release calls require' 's/^            cancelled = ProofIsCancelled(display);/            XFreeEventData(display, addressOf(event.xcookie));/'
check_refusal wrong-borrow 'borrowed record must match a declared C layout' 's/borrow (XIRawEvent raw/borrow (XIValuatorState raw/'
check_refusal borrow-write 'assignment requires writable scalar storage' 's/if (raw.type !=/raw.type = GenericEvent; if (raw.type !=/'
check_refusal view-write 'assignment requires writable scalar storage' 's/count = count + popCount(toInt(mask.At(index)));/mask.At(index) = mask.At(0);/'
check_refusal borrow-escape 'C local requires its exact scalar type' 's/cint first = toInt(mask.At(0));/cint first = mask;/'
check_refusal expired-view 'unknown or expired C interop name mask' 's/sample.x = x;/sample.x = mask.At(0);/'
check_refusal stale-owner 'borrow must come from a live acquired record' 's/sample.x = x;/borrow (XIRawEvent stale = event.xcookie.data) { sample.x = x; }/'
check_refusal borrow-await 'C interop is synchronous and cannot suspend' 's/count = count + popCount(toInt(mask.At(index)));/count = await mask.At(index);/'
check_refusal borrow-foreign-call 'C calls are forbidden during a native borrow' 's/count = count + popCount(toInt(mask.At(index)));/count = ProofIsCancelled(display);/'

check_lease_refusal() {
    local label=$1 entry=$2 pattern=$3 rewrite=$4
    local target="$work/refused-$label.o"
    sed "$rewrite" "$assets/$entry.pipe" > "$work/$label.pipe"
    if compile_lease "$work/$label.pipe" "$entry" x11_refused_lease release "$target" > "$work/$label.log" 2>&1; then
        printf 'Unexpectedly compiled %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$pattern" "$work/$label.log"
    test ! -e "$target"
}

check_lease_refusal lease-cookie CaptureFrame 'native lease requires one opaque owner' \
    's/Lease<XGrabPointer>/Lease<XGetEventData>/'
check_lease_refusal lease-wrong-context CaptureStart 'using lease requires a matching LeaseStart context' \
    's/using lease (capture,/using lease (display,/'
check_lease_refusal lease-lexical-reacquire CaptureStart 'a lease entry cannot acquire its leased resource lexically' \
    's/using lease (capture, /using (/'
check_lease_refusal lease-status-assignment CaptureStart 'native lease cleanup status is returned separately by the SDK' \
    's/            XUngrabPointer/            grabStatus = XUngrabPointer/'
check_lease_refusal lease-borrow-end CaptureFrame 'endLease requires a live frame lease outside a native borrow' \
    's/cint count = 0;/endLease(capture); cint count = 0;/'
check_lease_refusal lease-expired-view CaptureFrame 'unknown or expired C interop name mask' \
    's/sample.x = x;/sample.x = mask.At(0);/'
check_lease_refusal resource-key-missing SharedReleaseStart 'resource key requires a matching integer or Boolean parameter' \
    's/identifies(slot)/identifies(missing)/'
check_lease_refusal lease-success-boolean SharedReleaseStart 'C acquisition success requires a cint constant or literal' \
    's/succeeds == 0/succeeds == true/'
check_lease_refusal release-mutable-key SharedReleaseStart 'C release scalar arguments must be literals or C constants' \
    's/ProofReleaseSlot(owner, 1,/ProofReleaseSlot(owner, slot,/'

sed 's/ProofReleaseSlot(lease.Owner, 2,/ProofReleaseSlot(lease.Owner, 1,/' \
    "$assets/SharedReleaseFrame.pipe" > "$work/shared-release-conflict.pipe"
for profile in debug release; do
    compile_lease "$assets/SharedReleaseStart.pipe" SharedReleaseStart shared_release_start "$profile" "$work/shared-start.o"
    compile_lease "$assets/SharedReleaseFrame.pipe" SharedReleaseFrame shared_release_frame "$profile" "$work/shared-frame.o"
    compile_lease "$work/shared-release-conflict.pipe" SharedReleaseFrame shared_release_conflict "$profile" "$work/shared-conflict.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$assets" -I "$sdk/include" \
        "$assets/SharedRelease.cpp" "$work/shared-start.o" "$work/shared-frame.o" "$work/shared-conflict.o" \
        -o "$work/shared-release-$profile"
    env -i "$work/shared-release-$profile"
done

last_good="$work/pointer-sample-release.o"
sha256sum "$last_good" > "$work/last-good.sha256"
if compile "$work/wrong-size.pipe" release "$last_good" > "$work/retained-object.log" 2>&1; then
    printf '%s\n' 'Invalid layout replaced the existing object' >&2
    exit 1
fi
sha256sum --check --status "$work/last-good.sha256"

for invalid_index in -1 mask.Length; do
    stem="$work/range-$invalid_index"
    sed "s/mask.At(index)/mask.At($invalid_index)/" "$source" > "$stem.pipe"
    compile "$stem.pipe" release "$stem.o"
    link "$stem.o" "$stem" release
    env -i "$stem" --invalid-range
done
printf '%s\n' 'All checked C import and borrow controls passed'
