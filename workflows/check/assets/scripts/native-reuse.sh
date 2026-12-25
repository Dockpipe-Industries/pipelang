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
runs=$(gh api "$endpoint/workflows/ci.yml/runs?event=pull_request&head_sha=$source&per_page=20") ||
    build 'Could not read native runs.'
ids=$(jq -er --arg repo "$repo" --arg source "$source" --arg current "$GITHUB_RUN_ID" '
    label $stop | [.workflow_runs[] | select(
        .event == "pull_request" and .path == ".github/workflows/ci.yml" and
        .repository.full_name == $repo and .head_repository.full_name == $repo and
        .head_sha == $source and (.id | type == "number") and
        (.id | tostring) != $current
    )][:4] |
    # Do not reach past a newer failed or running qualification.
    .[] | if .status == "completed" and .conclusion == "success" then .id else break $stop end
' <<< "$runs") || build 'No successful same-repository PR run.'

while read -r id; do
    [[ "$id" =~ ^[1-9][0-9]*$ ]] || continue
    jobs=$(gh api "$endpoint/runs/$id/jobs?per_page=100") || continue
    # A deferred or reused run never executes archive staging. Never
    # accept a success from a different workflow or a partial job list.
    # Require the original successful jobs, including both aggregate gates.
    if jq -e --arg receipt "Qualified $key" '
        .total_count == (.jobs | length) and
        any(.jobs[]; .name == "Verify qualified dev SDK archives" and
            .conclusion == "success" and
            any(.steps[]; .name == $receipt and .conclusion == "success")) and
        ([.jobs[] | select(.conclusion == "success") | .name] as $passed |
            (["test", "test-windows", "linux-x64 / build", "linux-arm64 / build",
              "macos-arm64 / build", "windows-x64 / build", "windows-arm64 / build"] - $passed) == [])
    ' <<< "$jobs" >/dev/null; then
        echo "Reused [native run $id](https://github.com/$repo/actions/runs/$id) for $key." >> "$GITHUB_STEP_SUMMARY"
        printf 'run=%s\nskip=true\n' "$id" >> "$GITHUB_OUTPUT"
        exit 0
    fi
done <<< "$ids"
build 'No matching staged SDK qualification.'
