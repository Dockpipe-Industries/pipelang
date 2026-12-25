#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Real Git objects, fake Actions responses. Never contact GitHub in this suite.
set -euo pipefail
script="$PWD/workflows/check/assets/scripts/native-reuse.sh"
workflow="$PWD/.github/workflows/ci.yml"
directory=$(mktemp -d)
trap 'rm -rf -- "$directory"' EXIT
export GITHUB_REPOSITORY=Dockpipe-Industries/pipelang MATRIX=dev
export GITHUB_EVENT_PATH="$directory/event" GITHUB_OUTPUT="$directory/output"
export GITHUB_STEP_SUMMARY="$directory/summary"
export GITHUB_EVENT_NAME=pull_request GITHUB_SHA GITHUB_RUN_ID=999

gh() {
    case "$2" in
        */actions/workflows/ci.yml/runs\?*) cat runs ;;
        */actions/runs/123/jobs\?per_page=100) cat jobs ;;
        *) return 1 ;;
    esac
}
export -f gh
cd "$directory"
git init -q
git config --local commit.gpgSign false
export GIT_AUTHOR_NAME=fixture GIT_COMMITTER_NAME=fixture
export GIT_AUTHOR_EMAIL=ci@example.invalid GIT_COMMITTER_EMAIL=ci@example.invalid
git commit --allow-empty -qm base
base=$(git rev-parse HEAD)
echo lower > file
git add file
git commit -qm lower
lower=$(git rev-parse HEAD)
echo upper >> file
git commit -qam upper
source=$(git rev-parse HEAD)
tree=$(git rev-parse 'HEAD^{tree}')
GITHUB_SHA=$source

expect() {
    : > "$GITHUB_OUTPUT"
    bash "$script"
    if [[ "$(cat "$GITHUB_OUTPUT")" != "$1" ]]; then
        cat "$GITHUB_OUTPUT" "$GITHUB_STEP_SUMMARY" >&2
        exit 1
    fi
}

jq -n --arg base "$base" --arg head "$source" '{
    pull_request: {
        stack: {base: {ref:"dev", sha:$base}},
        head: {ref:"feature", sha:$head, repo:{full_name:env.GITHUB_REPOSITORY}}
    }
}' > event
identity="dev-v1-$base-$source-$tree"
expect "identity=$identity"
jq -n --arg source "$source" '{workflow_runs:[{
    id:123, event:"pull_request", path:".github/workflows/ci.yml",
    head_sha:$source, repository:{full_name:env.GITHUB_REPOSITORY},
    head_repository:{full_name:env.GITHUB_REPOSITORY}, status:"completed", conclusion:"success"
}]}' > original-runs
jq -n --arg receipt "Qualified $identity" '{
    jobs: ([{name:"Verify qualified dev SDK archives", conclusion:"success",
             steps:[{name:$receipt, conclusion:"success"}]}] +
        (["test","test-windows","linux-x64 / build","linux-arm64 / build",
          "macos-arm64 / build","windows-x64 / build","windows-arm64 / build"] |
          map({name:.,conclusion:"success"})))
} | .total_count = (.jobs | length)' > original-jobs
cp original-runs runs
cp original-jobs jobs
hit=$'run=123\nskip=true'
jq '.pull_request |= (.base = .stack.base | del(.stack) | .head.ref = "codex/land-stack-25")' event > landing
GITHUB_EVENT_PATH="$directory/landing" expect "identity=$identity"$'\n'"$hit"

GITHUB_EVENT_NAME=merge_group
candidate() {
    GITHUB_SHA=$(git commit-tree "$1" -p "$2" -p "$3" -m candidate)
    git checkout -q --detach "$GITHUB_SHA"
    jq -n --arg base "$2" '{merge_group:{
        base_ref:"refs/heads/dev",base_sha:$base,head_sha:env.GITHUB_SHA
    }}' > event
}
candidate "$tree" "$base" "$source"
expect "$hit"
GITHUB_RUN_ID=123 expect ''
# Advance the fake Actions service on each poll, without using runner time.
sleep() {
    echo poll >> polls
    case "$TRANSITION" in
        success)
            cp original-runs runs
            cp original-jobs ./jobs
            ;;
        startup)
            cp running-jobs ./jobs
            TRANSITION=success
            ;;
        failure|cancelled)
            jq --arg result "$TRANSITION" '.workflow_runs[0].conclusion=$result' original-runs > runs
            ;;
        missing)
            cp original-runs runs
            ;;
        superseded)
            jq '.workflow_runs |= ([ (.[0] | .id=124 | .conclusion="failure") ] + .)' original-runs > runs
            ;;
        timeout) SECONDS=7201 ;;
        *) return 1 ;;
    esac
}
export -f sleep
jq '.workflow_runs[0] |= (.status="in_progress" | .conclusion=null)' original-runs > running
jq -n --arg marker "Qualifying $identity" '{
    total_count:1, jobs:[{name:"Check native change scope", status:"completed",
        conclusion:"success", steps:[{name:$marker, conclusion:"success"}]}]
}' > running-jobs
for transition in success failure cancelled missing superseded timeout; do
    cp running runs
    cp running-jobs ./jobs
    : > polls
    if [[ "$transition" == success ]]; then
        TRANSITION=$transition expect "$hit"
    else
        TRANSITION=$transition expect ''
    fi
    test "$(wc -l < polls)" = 1
done

cp running runs
echo '{"jobs":[],"total_count":0}' > ./jobs
: > polls
TRANSITION=startup expect "$hit"
test "$(wc -l < polls)" = 2

cp running runs
for mutation in '.name="Qualifying other-tree"' '.conclusion="skipped"'; do
    jq ".jobs[0].steps[0] |= ($mutation)" running-jobs > ./jobs
    : > polls
    TRANSITION=unexpected expect ''
    test ! -s polls
done
cp running-jobs ./jobs
: > polls
GITHUB_RUN_ID=123 TRANSITION=unexpected expect ''
MATRIX=full TRANSITION=unexpected expect ''
test ! -s polls
cp original-runs runs
cp original-jobs ./jobs
echo 'In-flight native matrix waiting and fallback passed'
jq '.workflow_runs |= ([ (.[0] | .id=124 | .conclusion="failure") ] + .)' original-runs > runs
expect ''
cp original-runs runs
MATRIX=full expect ''
GITHUB_EVENT_NAME=push expect ''
GITHUB_REPOSITORY=another/repo expect ''
for mutation in '.conclusion="failure"' '.status="in_progress"' '.event="push"' \
    '.head_sha="old"' '.path="different"' '.head_repository.full_name="another/repo"'; do
    jq ".workflow_runs[0] |= ($mutation)" original-runs > runs
    expect ''
done
cp original-runs runs
for mutation in '.total_count=101' '.jobs[0].steps=[]' '.jobs[0].steps[0].name="wrong tree"' \
    '.jobs[0].steps[0].conclusion="skipped"' '.jobs[0].conclusion="skipped"' \
    '.jobs[2].conclusion="failure"' '.jobs[-1].conclusion="cancelled"'; do
    jq "$mutation" original-jobs > ./jobs
    expect ''
done
cp original-jobs jobs
candidate "$tree" "$lower" "$source"
expect ''
candidate "$lower^{tree}" "$base" "$source"
expect ''
candidate "$lower^{tree}" "$base" "$lower"
expect ''

# Run both required checks exactly as extracted from Actions.
export SCOPE=success STACKED=false DEFERRED=false SKIP_NATIVE=true REUSED_RUN=123
export LINUX_X64=skipped LINUX_ARM64=skipped MACOS_ARM64=skipped MACOS_X64=skipped
export WINDOWS_X64=skipped WINDOWS_ARM64=skipped ARCHIVES=skipped EXCHANGE=skipped
export NATIVE_RESULT=skipped IDENTICAL_TREE=false PERFORMANCE=false
for name in 'Require the selected native targets and SDK inventory' 'Require native qualification or verified PR deferral'; do
    awk -v name="$name" '
        $0 == "      - name: " name { selected = 1 }
        selected && /^        run: [|]$/ { running = 1; next }
        running && /^        [^ ]|^  [^ ]|^      -/ { exit }
        running { print substr($0, 11) }
    ' "$workflow" > gate
    test -s gate
    bash -eo pipefail gate
    GITHUB_EVENT_NAME=pull_request bash -eo pipefail gate
    for bad in REUSED_RUN=invalid MATRIX=full SCOPE=failure DEFERRED=true WINDOWS_ARM64=failure \
        ARCHIVES=cancelled GITHUB_EVENT_NAME=push; do
        if env "$bad" bash -eo pipefail gate; then
            echo "$name accepted $bad" >&2
            exit 1
        fi
    done
done
echo 'Native matrix receipt, queue identity and both required gates passed'
