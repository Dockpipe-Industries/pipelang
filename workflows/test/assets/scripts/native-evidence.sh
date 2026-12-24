#!/usr/bin/env bash
# Only a successful protected dev push can supply evidence for its direct PRs.
# Missing permissions, artifacts, or platform identity mean a fresh run.
set -euo pipefail

# Hash the selected evidence inputs in a stable order.
fingerprint() {
    local scope=$1
    local driver
    local proof=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?}
    local paths=(.)
    case "$scope" in
        language|extended|injection|projects|compiler-models|compiler-async|compiler-flow|libraries-core|libraries-json|json-normal|json-sanitizer) ;;
        *) return 1 ;;
    esac

    # Each POSIX driver is sourced only by its own shard. All common scripts,
    # fixtures, models, build settings and unknown files remain dependencies.
    for driver in language extended injection projects compiler compiler-models compiler-async compiler-flow libraries-runtime libraries-json; do
        case "$scope/$driver" in
            compiler-*/compiler|libraries-*/libraries-runtime) continue ;;
        esac
        if [[ "$scope" != "$driver" ]]; then
            paths+=(":(exclude,literal)workflows/test/assets/scripts/native-tests-$driver.sh")
        fi
    done
    if [[ "$scope" != libraries-core ]]; then
        paths+=(':(exclude,literal)tests/testing' ':(exclude,literal)tests/testing-async')
    fi
    if [[ "$scope" != libraries-json && "$scope" != json-* ]]; then
        paths+=(':(exclude,literal)tests/json')
    fi

    git diff --quiet "${GITHUB_SHA:?}" -- .
    git diff --cached --quiet "$GITHUB_SHA" -- .
    local untracked
    untracked=$(git ls-files --others --exclude-standard)
    [[ -z "$untracked" ]]
    [[ -d "$proof/sdk" && -d "$proof/build" ]]
    printf '%s\0' native-proof-v1 "$scope" "${ImageOS:?}" "${ImageVersion:?}" \
        "${PIPELANG_CXX_RESOURCE_PROFILE:?}" "${PIPELANG_NATIVE_RUNTIME_LINKAGE:-header-only}" \
        "$PWD" "$proof" "${PIPELANG_JSON_TEST_PROOF:-}"
    uname -sm
    sha256sum /usr/bin/cmake /usr/bin/c++ /usr/bin/ld "${DOCKPIPE_BIN:?}"
    if [[ $scope == injection && $(uname -m) == aarch64 ]]; then
        sha256sum /usr/bin/clang++-18
    fi
    dpkg-query -W -f='${binary:Package}\t${Version}\n' | LC_ALL=C sort
    git ls-files --stage -z -- "${paths[@]}"
    git ls-files -z -- "${paths[@]}" | xargs -0 -r sha256sum --zero --
    (
        cd "$proof"
        find sdk build -printf '%y %m %p\0' | LC_ALL=C sort -z
        find sdk build -type f -print0 | LC_ALL=C sort -z | xargs -0 -r sha256sum --zero
        find sdk build -type l -printf '%p -> %l\0' | LC_ALL=C sort -z
    )
}

# Reuse evidence only from the matching successful base workflow.
lookup() {
    local key=$1
    local repo=Dockpipe-Industries/pipelang
    local base=${BASE_SHA:?}
    [[ "$GITHUB_REPOSITORY" == "$repo" && "$GITHUB_EVENT_NAME" == pull_request ]]
    [[ "$GITHUB_BASE_REF" == dev && "$base" =~ ^[0-9a-f]{40}$ && "$key" =~ ^[0-9a-f]{64}$ ]]

    local run attempt
    local metadata
    metadata=$(gh api "repos/$repo/actions/workflows/ci.yml/runs?branch=dev&event=push&head_sha=$base&status=success&per_page=1" |
        jq -er --arg base "$base" --arg repo "$repo" '
            .workflow_runs[0] | select(.head_sha == $base and .head_branch == "dev"
                and .head_repository.full_name == $repo and .event == "push"
                and .path == ".github/workflows/ci.yml" and .conclusion == "success")
            | [.id, .run_attempt] | @tsv')
    read -r run attempt <<< "$metadata"
    [[ "$run" =~ ^[0-9]+$ && "$attempt" =~ ^[0-9]+$ ]]
    local prefix="proof-$attempt-$key-"
    local artifact checksum
    metadata=$(gh api "repos/$repo/actions/runs/$run/artifacts?per_page=100" |
        jq -er --arg prefix "$prefix" --argjson run "$run" '
            [.artifacts[] | select(.expired == false and .workflow_run.id == $run
                and (.name | startswith($prefix)))] | select(length == 1) | .[0]
            | [.id, (.name | ltrimstr($prefix))] | @tsv')
    read -r artifact checksum <<< "$metadata"
    [[ "$artifact" =~ ^[0-9]+$ && "$checksum" =~ ^[0-9a-f]{64}$ ]]
    printf 'run=%s\nartifact=%s\nchecksum=%s\n' "$run" "$artifact" "$checksum" >> "$GITHUB_OUTPUT"
    printf 'Matched dev run %s, artifact %s, input SHA-256 %s\n' "$run" "$artifact" "$key" |
        tee -a "$GITHUB_STEP_SUMMARY"
}

case "$1" in
    fingerprint)
        inputs=$(mktemp)
        trap 'rm -f -- "$inputs"' EXIT
        fingerprint "$2" > "$inputs"
        digest=$(sha256sum < "$inputs" | cut -d' ' -f1)
        printf 'key=%s\n' "$digest" >> "$GITHUB_OUTPUT"
        ;;
    lookup) lookup "$2" ;;
    *) exit 2 ;;
esac
