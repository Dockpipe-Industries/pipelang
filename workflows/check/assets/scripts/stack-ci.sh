#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Only a protected dev merge candidate may take over native qualification.
set -euo pipefail

require_matrix() {
    echo "Full native matrix required. $1" >> "$GITHUB_STEP_SUMMARY"
    exit 0
}

if [[ "$GITHUB_EVENT_NAME" != pull_request || "$GITHUB_REPOSITORY" != Dockpipe-Industries/pipelang ]]; then
    require_matrix "Outside the PipeLang PR workflow."
fi

if [[ "$STACK_ROLE" != intermediate ]]; then
    require_matrix "This event does not identify an intermediate PR."
fi

pr=$(jq -er '.pull_request.number | select(type == "number")' "$GITHUB_EVENT_PATH")
if ! current=$(gh api "repos/$GITHUB_REPOSITORY/pulls/$pr"); then
    require_matrix "Cannot confirm the live stack."
fi

# A re-run can carry a previous position, head, or landing branch.
if ! jq -e --slurpfile event "$GITHUB_EVENT_PATH" '
    $event[0].pull_request as $original |
    .state == "open" and .number == $original.number and
    .head.sha == $original.head.sha and
    .head.repo.full_name == "Dockpipe-Industries/pipelang" and
    .stack.base.ref == "dev" and $original.stack.base.ref == "dev" and
    .stack.base.sha == $original.stack.base.sha and
    .stack.number == $original.stack.number and
    .stack.size == $original.stack.size and
    .stack.position == $original.stack.position and
    .stack.position >= 1 and .stack.position < .stack.size
' <<< "$current" > /dev/null; then
    require_matrix "The live PR does not match the intermediate dev event."
fi

if ! rules=$(gh api "repos/$GITHUB_REPOSITORY/rules/branches/dev"); then
    require_matrix "Cannot confirm dev protections."
fi

if ! jq -e '
    any(.[]; .type == "merge_queue" and .parameters.grouping_strategy == "ALLGREEN") and
    any(.[]; .type == "pull_request") and
    ([
        .[] | select(.type == "required_status_checks") |
        .parameters.required_status_checks[] |
        select(.integration_id == 15368) | .context
    ] as $checks |
        (["test", "test-windows", "CodeQL (Actions)", "CodeQL (C/C++)"] - $checks) == [])
' <<< "$rules" > /dev/null; then
    require_matrix "The dev queue or required Actions checks are missing."
fi

echo "PR #$pr is an intermediate dev layer. A queue candidate needs its own matching qualification." >> "$GITHUB_STEP_SUMMARY"
echo 'deferred=true' >> "$GITHUB_OUTPUT"
