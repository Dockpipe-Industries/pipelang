#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Detect drift between the PR producers and the merge-only cancellation groups.
set -euo pipefail

workflows=.github/workflows
closed="$workflows/cancel-merged-pr.yml"
native="$workflows/ci.yml"
analysis="$workflows/codeql.yml"
title="$workflows/check-pr-stack-title.yml"

require_line() {
    if ! grep -Fqx -- "$2" "$1"; then
        echo "Missing concurrency contract in $1: $2" >&2
        exit 1
    fi
}

require_line "$closed" '    types: [closed]'
require_line "$closed" 'permissions: {}'
require_line "$closed" "  group: \${{ github.event.pull_request.merged && format('native-pipelang-pull_request-{0}', github.event.number) || github.run_id }}"
test "$(grep -Fc '    if: github.event.pull_request.merged' "$closed")" = 2
test "$(grep -Fc 'cancel-in-progress: true' "$closed")" = 3

# PR numbers must take precedence over the branch ref. On merge, that ref
# names the landing branch and could cancel its SDK publication.
grep -Fq "  group: native-pipelang-\${{ github.event_name }}-\${{ github.event.pull_request.number || " "$native"
require_line "$analysis" "  group: codeql-\${{ github.workflow }}-\${{ github.event.pull_request.number || github.ref }}"
require_line "$title" "  group: \${{ github.workflow }}-\${{ github.event.pull_request.number || format('manual-{0}', inputs.pr_number || github.ref) }}"

analysis_name=$(sed -n 's/^name: //p' "$analysis")
title_name=$(sed -n 's/^name: //p' "$title")
require_line "$closed" "      group: codeql-$analysis_name-\${{ github.event.number }}"
require_line "$closed" "      group: $title_name-\${{ github.event.number }}"
echo 'Merged PR cancellation groups match native, CodeQL and title checks'
