#!/usr/bin/env bash
# Execute the actual route and required check with fixture event data.
set -euo pipefail
workspace=$1
workflow=.github/workflows/ci.yml
export GITHUB_OUTPUT="$workspace/route-output"
export GITHUB_STEP_SUMMARY="$workspace/summary"
export GITHUB_REPOSITORY=fixture/repo PR_NUMBER=42

# Forks must reach archive verification. Only upstream dev pushes may
# retain a release or enter the publisher environment.
stage=$(sed -n '/^  stage-dev-sdk:$/,/^    runs-on:/p' "$workflow")
retain=$(sed -n '/^        id: release$/,/^        uses:/p' "$workflow")
publish=$(sed -n '/^  publish-dev-sdk:$/,/^    runs-on:/p' "$workflow")
[[ -n "$stage" && "$stage" != *github.repository* ]]
for condition in "$retain" "$publish"; do
    [[ "$condition" == *"github.repository == 'Dockpipe-Industries/pipelang'"* ]]
    [[ "$condition" == *"github.event_name == 'push'"* ]]
    [[ "$condition" == *"github.ref == 'refs/heads/dev'"* ]]
done

extract_step() {
    awk -v name="$1" '
        $0 == "      - name: " name { selected = 1 }
        selected && /^        run: [|]$/ { running = 1; next }
        running && /^        [^ ]|^  [^ ]|^      -/ { exit }
        running { print substr($0, 11) }
    ' "$workflow" > "$2"
    test -s "$2"
}

extract_step 'Select native targets from the landing branch' "$workspace/route"
extract_step 'Require the selected native targets and SDK inventory' "$workspace/gate"

gh() {
    case "$2" in
        */pulls/42)
            jq -n '{
                base: {ref: (env.IMMEDIATE_BASE // env.BASE_REF)},
                stack: (if env.LANDING == "" then null else {base: {ref: env.LANDING}} end)
            }'
            ;;
        */branches/sandbox) echo false ;;
        *) return 1 ;;
    esac
}
export -f gh

export STACKED=false
route() {
    : > "$GITHUB_OUTPUT"
    GITHUB_EVENT_NAME=$1 BASE_REF=$2 GITHUB_REF_NAME=$2 GROUP_BASE="refs/heads/$2" LANDING=${4:-} \
        bash -eo pipefail "$workspace/route"
    test "$(cat "$GITHUB_OUTPUT")" = "matrix=$3"
}

for branch in dev staging master; do
    expected=full
    if [[ "$branch" == dev ]]; then
        expected=dev
    fi
    for event in pull_request push merge_group; do
        route "$event" "$branch" "$expected"
    done
    route pull_request feature "$expected" "$branch"
    IMMEDIATE_BASE=feature route pull_request "$branch" "$expected" "$branch"
done
route pull_request dev full staging
route pull_request dev full master
route pull_request staging dev dev
# Native stacks can expose the landing branch as github.base_ref.
IMMEDIATE_BASE=feature route pull_request dev dev dev
route workflow_dispatch dev full

# A stale event must match neither an unrelated PR nor a different stack.
for landing in "" dev; do
    : > "$GITHUB_OUTPUT"
    if GITHUB_EVENT_NAME=pull_request BASE_REF=master IMMEDIATE_BASE=feature LANDING="$landing" \
        bash -eo pipefail "$workspace/route"; then
        echo 'Unrelated event base permitted native routing' >&2
        exit 1
    fi
    test ! -s "$GITHUB_OUTPUT"
done

# Unavailable stack metadata must never grant an exemption or select dev.
: > "$GITHUB_OUTPUT"
if GITHUB_EVENT_NAME=pull_request BASE_REF=dev PR_NUMBER=43 \
    bash -eo pipefail "$workspace/route"; then
    echo 'Missing pull request metadata permitted native routing' >&2
    exit 1
fi
test ! -s "$GITHUB_OUTPUT"

export SCOPE=success SKIP_NATIVE=false PERFORMANCE=false EXCHANGE=success ARCHIVES=success
# Both snapshots must agree that the PR is standalone before skipping checkout.
STACKED=true route pull_request sandbox full sandbox
STACKED=true route pull_request sandbox full
route pull_request sandbox full sandbox
: > "$GITHUB_OUTPUT"
GITHUB_EVENT_NAME=pull_request BASE_REF=sandbox LANDING='' bash -eo pipefail "$workspace/route"
grep -Fxq skip_native=true "$GITHUB_OUTPUT"
grep -Fxq matrix=full "$GITHUB_OUTPUT"

export LINUX_X64=success LINUX_ARM64=success WINDOWS_X64=success WINDOWS_ARM64=success
export MACOS_ARM64=success MACOS_X64=skipped MATRIX=dev

reject_result() {
    if env "$1=$2" bash -eo pipefail "$workspace/gate" > /dev/null; then
        echo "Accepted $1=$2 on $MATRIX" >&2
        exit 1
    fi
}

reject_result MATRIX ""
reject_result MATRIX unknown
GITHUB_EVENT_NAME=pull_request SKIP_NATIVE=true ARCHIVES=skipped bash -eo pipefail "$workspace/gate"
for MATRIX in dev full; do
    if [[ "$MATRIX" == full ]]; then
        MACOS_X64=success
        reject_result MACOS_X64 skipped
    else
        reject_result MACOS_X64 success
    fi
    bash -eo pipefail "$workspace/gate"
    reject_result MACOS_X64 failure
    reject_result MACOS_X64 cancelled
    for target in SCOPE LINUX_X64 LINUX_ARM64 WINDOWS_X64 WINDOWS_ARM64 MACOS_ARM64 EXCHANGE ARCHIVES; do
        for result in skipped failure cancelled; do
            reject_result "$target" "$result"
        done
    done
done
echo 'Native matrix routes and aggregate checks passed'

# Only the verified intermediate PR may defer. A queue skip needs its own evidence.
export MATRIX=dev STACKED=true DEFERRED=true SKIP_NATIVE=true ARCHIVES=skipped
export GITHUB_EVENT_NAME=pull_request
bash -eo pipefail "$workspace/gate"
reject_result DEFERRED false
reject_result MATRIX full
reject_result GITHUB_EVENT_NAME merge_group
reject_result SCOPE failure
export GITHUB_EVENT_NAME=merge_group STACKED=false
reject_result SKIP_NATIVE true
echo 'Intermediate deferral and mandatory queue qualification passed'

# Replay uses an existing archive and has no ordinary SDK producers.
# Require the replay guard before any alternative can enable desktop TLS.
for job in tls-macos-arm64 tls-macos-x64; do
    condition=$(sed -n "/^  $job:$/,/^    uses:/p" "$workflow")
    guard="(github.event_name != 'workflow_dispatch' || inputs.desktop_replay == 'none') &&"
    [[ "$condition" == *"$guard"* ]]
    prefix=${condition%%"$guard"*}
    [[ "$prefix" != *"||"* ]]
done
test "$(grep -Fc '    if: *qualify-desktop-tls' "$workflow")" = 2
