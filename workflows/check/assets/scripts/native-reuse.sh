#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# GitHub's run head_sha is the source commit. The PR checkout can be a
# different tree. Bind both to the exact dev revision using Actions metadata.
set -euo pipefail

build() {
    echo "Native qualification required. $1" >> "$GITHUB_STEP_SUMMARY"
    exit 0
}

repo=Dockpipe-Industries/pipelang
[[ "$GITHUB_REPOSITORY" == "$repo" && "$MATRIX" == dev ]] || build 'Outside dev.'
[[ "$(git rev-parse HEAD)" == "$GITHUB_SHA" ]] || exit 1
tree=$(git rev-parse 'HEAD^{tree}')

case "$GITHUB_EVENT_NAME" in
    pull_request)
        source=$(jq -er --arg repo "$repo" '
            .pull_request | select(.head.repo.full_name == $repo) | .head.sha
        ' "$GITHUB_EVENT_PATH") || build 'Foreign head.'
        base=$(jq -er '.pull_request | (.stack.base // .base) | select(.ref == "dev") | .sha' "$GITHUB_EVENT_PATH") ||
            build 'Unverified landing branch.'
        ;;
    merge_group)
        base=$(jq -er --arg sha "$GITHUB_SHA" '
            .merge_group | select(.base_ref == "refs/heads/dev" and .head_sha == $sha) | .base_sha
        ' "$GITHUB_EVENT_PATH") || build 'Unverified queue event.'
        read -r parent source extra <<< "$(git show -s --format=%P HEAD)"
        [[ "$parent" == "$base" && -z "$extra" ]] || build 'Different queue parents.'
        ;;
    *) build 'Outside PR and queue validation.' ;;
esac

[[ "$base" =~ ^[a-f0-9]{40}$ && "$source" =~ ^[a-f0-9]{40}$ ]] || build 'Invalid commit identity.'
git merge-base --is-ancestor "$base" "$source" || build 'Update the source from dev before reusing CI.'
[[ "$(git rev-parse "$source^{tree}")" == "$tree" ]] || build 'Candidate differs from source.'

key="dev-v1-$base-$source-$tree"
if [[ "$GITHUB_EVENT_NAME" == pull_request ]]; then
    echo "identity=$key" >> "$GITHUB_OUTPUT"
    # A stack tip always produces fresh evidence. Its separate landing PR
    # has the same head commit and may consume that evidence.
    jq -e '.pull_request.stack == null and (.pull_request.head.ref | startswith("codex/land-stack-"))' \
        "$GITHUB_EVENT_PATH" >/dev/null || build 'Original PR qualification.'
fi

endpoint="repos/$repo/actions"
list_candidates() {
    gh api "$endpoint/workflows/ci.yml/runs?event=pull_request&head_sha=$source&per_page=20" |
        jq -er --arg repo "$repo" --arg source "$source" --arg current "$GITHUB_RUN_ID" '
            [.workflow_runs[] | select(
                .event == "pull_request" and .path == ".github/workflows/ci.yml" and
                .repository.full_name == $repo and .head_repository.full_name == $repo and
                .head_sha == $source and (.id | type == "number") and
                (.id | tostring) != $current
            )][:4][] | [.id, .status, .conclusion] | @tsv
        '
}

# The scope marker is permission to wait only. A waiting run cannot emit
# this marker until its own reuse decision is complete.
matching_matrix() {
    jq -e --arg marker "Qualifying $key" '
        any(.jobs[]; .name == "Check native change scope" and
            any(.steps[]; .name == $marker and .conclusion == "success"))
    ' <<< "$jobs" >/dev/null
}

verified_matrix() {
    jq -e --arg receipt "Qualified $key" '
        .total_count == (.jobs | length) and
        any(.jobs[]; .name == "Verify qualified dev SDK archives" and
            .conclusion == "success" and
            any(.steps[]; .name == $receipt and .conclusion == "success")) and
        ([.jobs[] | select(.conclusion == "success") | .name] as $passed |
            (["test", "test-windows", "linux-x64 / build", "linux-arm64 / build",
              "macos-arm64 / build", "windows-x64 / build", "windows-arm64 / build"] - $passed) == [])
    ' <<< "$jobs" >/dev/null
}

# Keep the wait well below the dev queue timeout so a cold build can still run.
deadline=$((SECONDS + 7200))
startup_deadline=$((SECONDS + 120))
waiting_for=''
while true; do
    candidates=$(list_candidates) || build 'No matching PR run available.'
    while IFS=$'\t' read -r id status conclusion; do
        [[ "$id" =~ ^[1-9][0-9]*$ ]] || build 'Invalid PR run identity.'
        if [[ "$status" == completed && "$conclusion" != success ]]; then
            build "PR run $id ended without success."
        fi
        jobs=$(gh api "$endpoint/runs/$id/jobs?per_page=100") || build 'Cannot verify PR jobs.'
        if [[ "$status" == completed ]]; then
            if verified_matrix; then
                echo "Reused [native run $id](https://github.com/$repo/actions/runs/$id) for $key." >> "$GITHUB_STEP_SUMMARY"
                printf 'run=%s\nskip=true\n' "$id" >> "$GITHUB_OUTPUT"
                exit 0
            fi
            # A completed landing PR may itself have reused the original tip.
            [[ "$waiting_for" != "$id" ]] || build 'Finished run lacks matching SDK verification.'
            continue
        fi

        case "$status" in
            queued|pending|in_progress) ;;
            *) build "Cannot verify PR run state for $id." ;;
        esac
        if matching_matrix; then
            if [[ "$waiting_for" != "$id" ]]; then
                echo "Waiting for [native run $id](https://github.com/$repo/actions/runs/$id) for $key." >> "$GITHUB_STEP_SUMMARY"
                waiting_for=$id
            fi
        elif (( SECONDS >= startup_deadline )) ||
             ! jq -e '(.jobs | length) == 0 or any(.jobs[]; .name == "Check native change scope" and
                 (.status == "queued" or .status == "in_progress"))' <<< "$jobs" >/dev/null; then
            build "PR run $id has no matching matrix in progress."
        fi
        (( SECONDS < deadline )) || build "Wait for PR run $id timed out."
        echo "Waiting for native PR run $id ($status)."
        sleep 30
        # Recheck the latest run and its provenance, including superseding runs.
        continue 2
    done <<< "$candidates"
    build 'No matching staged SDK qualification.'
done
