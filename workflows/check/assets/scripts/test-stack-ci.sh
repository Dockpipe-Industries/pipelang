#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

directory=$(mktemp -d)
trap 'rm -rf -- "$directory"' EXIT
export GITHUB_OUTPUT="$directory/output"
export GITHUB_STEP_SUMMARY="$directory/summary"
export GITHUB_EVENT_PATH="$directory/event"
export GITHUB_REPOSITORY=Dockpipe-Industries/pipelang
export GITHUB_EVENT_NAME=pull_request
export STACK_ROLE=intermediate
export LIVE_PR="$directory/live"
export LIVE_RULES="$directory/rules"

# Keep credentials and the network out of the contract suite.
gh() {
    case "$2" in
        repos/Dockpipe-Industries/pipelang/pulls/20) cat "$LIVE_PR" ;;
        repos/Dockpipe-Industries/pipelang/rules/branches/dev) cat "$LIVE_RULES" ;;
        *) return 1 ;;
    esac
}
export -f gh

cat > "$directory/original" <<'JSON'
{
  "number": 20,
  "state": "open",
  "head": {
    "sha": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
    "repo": {"full_name": "Dockpipe-Industries/pipelang"}
  },
  "stack": {
    "number": 25, "position": 1, "size": 3,
    "base": {"ref": "dev", "sha": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}
  }
}
JSON
cat > "$directory/protected" <<'JSON'
[
  {"type": "pull_request"},
  {"type": "merge_queue", "parameters": {"grouping_strategy": "ALLGREEN"}},
  {"type": "required_status_checks", "parameters": {"required_status_checks": [
    {"context": "test", "integration_id": 15368},
    {"context": "test-windows", "integration_id": 15368},
    {"context": "CodeQL (Actions)", "integration_id": 15368},
    {"context": "CodeQL (C/C++)", "integration_id": 15368}
  ]}}
]
JSON

route() {
    local expected=$1
    jq "${2:-.}" "$directory/original" > "$LIVE_PR"
    jq "${3:-.}" "$directory/protected" > "$LIVE_RULES"
    : > "$GITHUB_OUTPUT"
    bash workflows/check/assets/scripts/stack-ci.sh
    if [[ "$(cat "$GITHUB_OUTPUT")" != "$expected" ]]; then
        cat "$GITHUB_STEP_SUMMARY" >&2
        exit 1
    fi
}

jq '{pull_request: .}' "$directory/original" > "$GITHUB_EVENT_PATH"
route deferred=true
route '' '.head.sha = "changed"'
route '' '.stack.position = 3'
route '' '.stack.size = 4'
route '' '.stack = null'
route '' '.head.repo.full_name = "fork/pipelang"'
route '' '.state = "closed"'
route '' '.' 'del(.[1])'
route '' '.' '.[1].parameters.grouping_strategy = "HEADGREEN"'
route '' '.' 'del(.[2].parameters.required_status_checks[1])'
route '' '.' '.[2].parameters.required_status_checks[0].integration_id = 1'
STACK_ROLE=tip route ''
GITHUB_EVENT_NAME=merge_group route ''
GITHUB_EVENT_NAME=push route ''
jq '.stack.base.ref = "staging" | {pull_request: .}' "$directory/original" > "$GITHUB_EVENT_PATH"
route '' '.stack.base.ref = "staging"'

# Execute the Windows required check with Actions' fail-fast shell.
workflow=.github/workflows/ci.yml
sed -n '/^  test-windows:$/,/^  # This manual diagnostic/p' "$workflow" |
    sed '1,/^        run: |$/d;$d;s/^          //' > "$directory/gate"
test -s "$directory/gate"
export SCOPE=success STACKED=true DEFERRED=true IDENTICAL_TREE=false
export NATIVE_RESULT=skipped ARCHIVES=skipped
gate() {
    bash -eo pipefail "$directory/gate"
}
reject_gate() {
    if gate; then
        echo "Unexpected required-check success for $GITHUB_EVENT_NAME, $SCOPE, $NATIVE_RESULT, $ARCHIVES" >&2
        exit 1
    fi
}
gate
SCOPE=failure reject_gate
GITHUB_EVENT_NAME=merge_group reject_gate
DEFERRED=false
reject_gate
NATIVE_RESULT=success
ARCHIVES=success
gate
GITHUB_EVENT_NAME=merge_group
STACKED=false
gate
ARCHIVES=failure reject_gate
ARCHIVES=skipped reject_gate
NATIVE_RESULT=cancelled reject_gate
NATIVE_RESULT=failure reject_gate
SCOPE=skipped reject_gate
echo 'Stack routing and native qualification gates passed'

# A docs-only upper layer must still qualify changes inherited from below.
sed -n '/^        id: diff$/,/^      - name: Qualifying /p' "$workflow" |
    sed '1,/^        run: |$/d;$d;s/^          //' > "$directory/scope"
test -s "$directory/scope"
(
    cd "$directory"
    git init -q
    git config --local commit.gpgSign false
    export GIT_AUTHOR_NAME=fixture GIT_COMMITTER_NAME=fixture
    export GIT_AUTHOR_EMAIL=ci@example.invalid GIT_COMMITTER_EMAIL=ci@example.invalid
    git commit -qm base --allow-empty
    export BASE_SHA HEAD_SHA QUEUE_SHA MATRIX=dev
    BASE_SHA=$(git rev-parse HEAD)
    mkdir -p modules/tls
    echo change > modules/tls/fixture
    git add modules/tls/fixture
    git commit -qm lower
    echo prose > README.md
    git add README.md
    git commit -qm upper
    HEAD_SHA=$(git rev-parse HEAD)
    QUEUE_SHA=$HEAD_SHA
    for GITHUB_EVENT_NAME in pull_request merge_group; do
        : > "$GITHUB_OUTPUT"
        STACKED=true bash -eo pipefail scope
        test "$(cat "$GITHUB_OUTPUT")" = portable_tls=true
    done
    if QUEUE_SHA=$BASE_SHA bash -eo pipefail scope; then
        echo 'Accepted a checkout other than the queue candidate' >&2
        exit 1
    fi
    BASE_SHA=$(git rev-parse HEAD^)
    : > "$GITHUB_OUTPUT"
    GITHUB_EVENT_NAME=pull_request STACKED=true bash -eo pipefail scope
    test ! -s "$GITHUB_OUTPUT"
    GITHUB_EVENT_NAME=pull_request STACKED=false TARGET_BRANCH=dev bash -eo pipefail scope
    grep -Fxq skip_native=true "$GITHUB_OUTPUT"
)
echo 'Cumulative path selection and queue checkout verification passed'
