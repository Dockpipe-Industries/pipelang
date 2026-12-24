#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

# The pinned macOS ARM64 producer also uses hosted-only on dev pushes.
jq -e --arg prefix "$1" --arg run "$2" --arg repo "$3" '
    (.expired == false) and (.name | startswith($prefix)) and
    (.name | ltrimstr($prefix) |
        if $prefix == "native-sdk-macos-26-" then ltrimstr("performance-") else . end |
        test("^[1-9][0-9]*$")) and
    ((.workflow_run.id | tostring) == $run) and
    ((.workflow_run.head_repository_id | tostring) == $repo)'
