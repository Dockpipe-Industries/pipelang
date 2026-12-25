#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Prepare an independent draft for one reviewed, linear dev stack. Never
# retarget, enqueue, close or modify any of the individual review PRs.
set -euo pipefail

stop() {
    echo "$1" >&2
    exit 1
}

mode=${2:---preview}
if [[ ! ${1:-} =~ ^[1-9][0-9]*$ || $# -gt 2 || ( "$mode" != --preview && "$mode" != --create ) ]]; then
    stop 'Usage: stack-landing.sh STACK_NUMBER [--preview|--create]'
fi
repo=Dockpipe-Industries/pipelang
number=$1
stack=$(gh api "repos/$repo/stacks/$number")
layers=$(jq -er --argjson number "$number" '
    select(.open and .number == $number and .base.ref == "dev" and
        (.pull_requests | length) >= 2 and
        all(.pull_requests[]; .state == "open" and .draft == false and
            .head.repo.id == 1429006269 and .base.repo.id == 1429006269 and
            (.head.sha | test("^[0-9a-f]{40}$")) and (.number | type == "number"))) |
    .pull_requests[] | [.number, .base.ref, .head.ref, .head.sha] | @tsv
' <<< "$stack") || stop 'Expected a complete, ready, same-repository stack targeting dev.'

base=$(gh api "repos/$repo/commits/dev" --jq .sha)
parent=$base
target=dev
body="Single landing candidate for https://github.com/$repo/stack/$number"
while IFS=$'\t' read -r pr branch head sha; do
    [[ "$branch" == "$target" ]] || stop "Unexpected base on #$pr."
    # shellcheck disable=SC2016 # GraphQL owns the variable substitution.
    result=$(gh api graphql -F number="$pr" -f query='
        query($number: Int!) {
          repository(owner:"Dockpipe-Industries", name:"pipelang") {
            pullRequest(number:$number) {
              mergeQueueEntry { state }
              headRefOid
              reviewDecision
              reviewThreads(first:100) { nodes { isResolved } pageInfo { hasNextPage } }
            }
          }
        }')
    jq -e --arg sha "$sha" '
        .data.repository.pullRequest |
        .headRefOid == $sha and .mergeQueueEntry == null and
        (.reviewDecision == null or .reviewDecision == "APPROVED") and
        .reviewThreads.pageInfo.hasNextPage == false and all(.reviewThreads.nodes[]; .isResolved)
    ' <<< "$result" >/dev/null || stop "#$pr is queued, changed or awaiting review."
    git merge-base --is-ancestor "$parent" "$sha" ||
        stop "Cannot prove ancestry for #$pr. Fetch all stack heads and dev first."
    checks=$(gh pr checks "$pr" --repo "$repo" --required --json name,state)
    jq -e '
        all(.[]; .state == "SUCCESS" or .state == "SKIPPED") and
        (["test","test-windows","CodeQL (Actions)","CodeQL (C/C++)"] -
            [.[] | select(.state == "SUCCESS") | .name]) == []
    ' <<< "$checks" >/dev/null || stop "Required checks incomplete on #$pr."
    body+=$'\n'"- #$pr at $sha"
    parent=$sha
    target=$head
done <<< "$layers"

branch="codex/land-stack-$number-${parent:0:12}"
echo "$body"
echo "Proposed draft $branch -> dev at $base"
if [[ "$mode" == --create ]]; then
    current=$(gh api "repos/$repo/stacks/$number" --jq '.pull_requests | map(.head.sha)')
    [[ "$current" == "$(jq '.pull_requests | map(.head.sha)' <<< "$stack")" ]] ||
        stop 'Stack changed during preflight.'
    [[ "$(gh api "repos/$repo/commits/dev" --jq .sha)" == "$base" ]] ||
        stop 'Dev changed during preflight.'

    # A previous attempt may have created the branch before the PR request failed.
    refs=$(gh api "repos/$repo/git/matching-refs/heads/$branch")
    existing=$(jq -er --arg ref "refs/heads/$branch" '
        [.[] | select(.ref == $ref)] |
        if length == 0 then "absent"
        elif length == 1 then .[0].object.sha
        else error("Ambiguous landing branch") end
    ' <<< "$refs")
    if [[ "$existing" == absent ]]; then
        gh api --method POST "repos/$repo/git/refs" -f ref="refs/heads/$branch" -f sha="$parent" --silent
    else
        [[ "$existing" == "$parent" ]] || stop "Refusing to reuse $branch at a different commit."
        pulls=$(gh api "repos/$repo/pulls?state=open&base=dev&head=Dockpipe-Industries:$branch")
        draft=$(jq -er --arg sha "$parent" '
            if length == 0 then "absent"
            elif length == 1 and .[0].draft and .[0].head.sha == $sha and .[0].head.repo.id == 1429006269
            then .[0].html_url
            else error("Unexpected open landing PR") end
        ' <<< "$pulls")
        if [[ "$draft" != absent ]]; then
            echo "$draft"
            exit 0
        fi
    fi
    gh pr create --draft --repo "$repo" --base dev --head "$branch" \
        --title "Land reviewed stack #$number on dev" --body "$body"
fi
