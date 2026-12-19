#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_X11_SDK:?Select the installed SDK prefix}"
: "${PIPELANG_X11_SDK_SHA256:?Pin the installed SDK manifest SHA256}"
: "${PIPELANG_X11_PROOF:?Select a fresh absolute proof directory outside the checkout}"

case "${1:-}" in
    --group)
        inside=false
        ;;
    --inside)
        inside=true
        ;;
    *)
        exit 64
        ;;
esac
[[ $# -eq 2 ]]
group=$2
case "$group" in
    legacy|records|ownership|services|filehandle|retained|atomic|job|jobbytes|numerics|callbacks|valuecontext|metadata|borrowedoutput|dependentoutput|staticmodel|inlinescalar|retainedslots|retainedslotsmacros|callbackprojection|siblings|aggregateerrors|staticunits)
        ;;
    *)
        printf 'Unknown qualification group %s\n' "$group" >&2
        exit 64
        ;;
esac

selected_group=${PIPELANG_X11_CASE:-all}
case "$selected_group" in
    all|legacy|records|ownership|services|filehandle|retained|atomic|job|jobbytes|numerics|callbacks|valuecontext|metadata|borrowedoutput|dependentoutput|staticmodel|inlinescalar|retainedslots|retainedslotsmacros|callbackprojection|siblings|aggregateerrors|staticunits)
        ;;
    *)
        printf 'Unknown qualification selection %s\n' "$selected_group" >&2
        exit 64
        ;;
esac
if [[ "$selected_group" != all && "$selected_group" != "$group" ]]; then
    exit
fi

sdk=$PIPELANG_X11_SDK
proof=$PIPELANG_X11_PROOF
if [[ "$inside" == false && "$group" != legacy ]]; then
    proof="$proof/$group"
fi
cxx=${PIPELANG_CXX:-/usr/bin/c++}
runner="$sdk/bin/pipelang-contained"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
script=$(realpath "$0")
assets=$(dirname "$script")
verification_proof=$proof
case "$group" in
    staticunits)
        verification_script="$assets/verify-static-units.sh"
        ;;
    aggregateerrors)
        verification_script="$assets/verify-aggregate-errors.sh"
        ;;
    siblings)
        verification_script="$assets/verify-siblings.sh"
        verification_proof="$proof/results"
        ;;
    callbackprojection)
        verification_script="$assets/verify-callback-projection.sh"
        ;;
    retainedslotsmacros)
        verification_script="$assets/verify-retained-slots-macros.sh"
        verification_proof="$proof/results"
        ;;
    retainedslots)
        verification_script="$assets/verify-retained-slots.sh"
        verification_proof="$proof/results"
        ;;
    inlinescalar)
        verification_script="$assets/verify-inline-scalar.sh"
        verification_proof="$proof/results"
        ;;
    staticmodel)
        verification_script="$assets/verify-static-model-function.sh"
        verification_proof="$proof/results"
        ;;
    dependentoutput)
        verification_script="$assets/verify-dependent-output.sh"
        verification_proof="$proof/results"
        ;;
    borrowedoutput)
        verification_script="$assets/verify-borrowed-output.sh"
        verification_proof="$proof/results"
        ;;
    metadata)
        verification_script="$assets/verify-metadata.sh"
        verification_proof="$proof/results"
        ;;
    legacy)
        verification_script="$assets/verify.sh"
        ;;
    ownership)
        verification_script="$assets/verify-ownership.sh"
        ;;
    records)
        verification_script="$assets/verify-records.sh"
        verification_proof="$proof/results"
        ;;
    services)
        verification_script="$assets/verify-services.sh"
        ;;
    filehandle)
        verification_script="$assets/verify-file-handle.sh"
        verification_proof="$proof/results"
        ;;
    valuecontext)
        verification_script="$assets/verify-value-context.sh"
        verification_proof="$proof/results"
        ;;
    callbacks)
        verification_script="$assets/verify-owned-callback.sh"
        verification_proof="$proof"
        ;;
    jobbytes)
        verification_script="$assets/verify-job-bytes.sh"
        verification_proof="$proof"
        ;;
    job)
        verification_script="$assets/verify-job.sh"
        verification_proof="$proof"
        ;;
    atomic)
        verification_script="$assets/verify-atomic.sh"
        verification_proof="$proof/results"
        ;;
    numerics)
        verification_script="$assets/verify-ordered-sum.sh"
        verification_proof="$proof/results"
        ;;
    retained)
        verification_script="$assets/verify-retained-lease.sh"
        verification_proof="$proof/results"
        ;;
esac
[[ -f "$verification_script" ]]
for path in "$sdk" "$proof"; do
    if [[ "$path" != /* || "$(realpath -m "$path")" != "$path" ]]; then
        printf 'Expected a canonical absolute path: %s\n' "$path" >&2
        exit 64
    fi
done
[[ "$cxx" == /* && -x "$cxx" ]]
[[ "$(uname -s)" == Linux && "$(uname -m)" == x86_64 && "$proof/" != "$PWD/"* ]]

if [[ "$inside" == false ]]; then
    printf '%s  %s\n' "$PIPELANG_X11_SDK_SHA256" "$manifest" | sha256sum --check --status
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$PIPELANG_X11_SDK_SHA256"
    mkdir -p "$(dirname "$proof")"
    mkdir "$proof"
    printf '%s\n' "$PIPELANG_X11_SDK_SHA256" > "$proof/sdk-manifest.sha256"
    "$runner" job --output "$proof/job" --estate "$proof" --timeout 180 -- \
        /usr/bin/env PIPELANG_X11_SDK="$sdk" PIPELANG_X11_SDK_SHA256="$PIPELANG_X11_SDK_SHA256" \
        PIPELANG_X11_LINK_SDK="${PIPELANG_X11_LINK_SDK:-}" PIPELANG_X11_LINK_SHA256="${PIPELANG_X11_LINK_SHA256:-}" \
        PIPELANG_X11_LLC="${PIPELANG_X11_LLC:-}" \
        PIPELANG_CALLBACK_PROJECTION_CONTROL_ONLY="${PIPELANG_CALLBACK_PROJECTION_CONTROL_ONLY:-0}" \
        PIPELANG_X11_PROOF="$proof" PIPELANG_CXX="$cxx" /bin/bash "$script" --inside "$group"
    exit
fi

: "${CONTAINED_JOB_SLICE:?X11 verification requires aggregate containment}"
verification_options=()
if [[ "$group" == callbackprojection ]]; then
    verification_options+=("${PIPELANG_CALLBACK_PROJECTION_CONTROL_ONLY:-0}")
fi
if ! "$runner" unit --output "$proof/x11" --estate "$proof" --timeout 150 -- \
    /bin/bash "$verification_script" "$sdk" "$cxx" "$verification_proof" \
        "$PIPELANG_X11_LINK_SDK" "$PIPELANG_X11_LINK_SHA256" "$PIPELANG_X11_LLC" "${verification_options[@]}"; then
    tail -c 8000 "$proof/x11.output" >&2
    exit 1
fi
cat "$proof/x11.output"
