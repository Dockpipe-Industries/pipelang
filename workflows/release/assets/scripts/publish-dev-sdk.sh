#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

release_dir=$1
: "${GITHUB_REPOSITORY:?}" "${GITHUB_SERVER_URL:?}" "${GITHUB_SHA:?}" "${GITHUB_RUN_ID:?}"
[[ "$GITHUB_SHA" =~ ^[0-9a-f]{40}$ && "$GITHUB_RUN_ID" =~ ^[0-9]+$ ]]

tag="sdk-dev-$GITHUB_SHA"
tag_ref="refs/tags/$tag"
repository_url="$GITHUB_SERVER_URL/$GITHUB_REPOSITORY.git"
releases="repos/$GITHUB_REPOSITORY/releases"
assets=(
    pipelang-sdk-linux-{x64,arm64}.tar.gz
    pipelang-sdk-macos-arm64.tar.gz
    pipelang-sdk-windows-{x64,arm64}.tar.gz
    sdk-release.json
    SHA256SUMS.txt
)

resolve_tag() {
    local refs status
    if refs=$(git ls-remote --exit-code "$repository_url" "$tag_ref" "$tag_ref^{}"); then
        awk -v ref="$tag_ref" '
            $2 == ref { direct = $1 }
            $2 == ref "^{}" { peeled = $1 }
            END {
                if (peeled != "") print peeled
                else if (direct != "") print direct
                else exit 1
            }
        ' <<< "$refs"
    else
        status=$?
        # Git returns 2 for an absent tag and another code for a failed lookup.
        if [[ "$status" -ne 2 ]]; then
            return "$status"
        fi
    fi
}

require_matching_tag() {
    if [[ -n "$1" && "$1" != "$GITHUB_SHA" ]]; then
        echo "$tag points to $1, expected $GITHUB_SHA" >&2
        return 1
    fi
}

target=$(resolve_tag)
require_matching_tag "$target"
published=$(gh api --paginate --slurp "$releases?per_page=100" |
    jq -ce --arg tag "$tag" '[.[][] | select(.tag_name == $tag and (.draft | not))]')
if [[ "$published" != '[]' ]]; then
    if [[ "$target" != "$GITHUB_SHA" ]] ||
        ! jq -e --args '$ARGS.positional as $names |
            length == 1 and (.[0] | .prerelease and
            ([.assets[] | select(.state == "uploaded") | .name] | sort) == ($names | sort))' \
            "${assets[@]}" <<< "$published" >/dev/null; then
        echo "Existing release for $tag lacks the matching tag or complete prerelease assets" >&2
        exit 1
    fi
    echo "Dev SDK already published for $GITHUB_SHA"
    exit 0
fi

for name in "${assets[@]}"; do
    test -s "$release_dir/$name"
done
bash "$(dirname "$0")/verify-dev-sdk.sh" "$release_dir" "$GITHUB_SHA" "$GITHUB_RUN_ID" dev

# This attempt owns a numeric ID. A draft left behind by an interrupted attempt
# cannot be selected or published by a subsequent run.
release_id=$(gh api --method POST "$releases" \
    -f tag_name="$tag" -f target_commitish="$GITHUB_SHA" \
    -F draft=true -F prerelease=true -f make_latest=false \
    -f name="PipeLang dev SDK ${GITHUB_SHA::12}" \
    -f body="Qualified Linux and Windows (x64 and ARM64) and macOS ARM64 SDKs from $GITHUB_SERVER_URL/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID." \
    --jq '.id')
[[ "$release_id" =~ ^[0-9]+$ ]]

for name in "${assets[@]}"; do
    asset="$release_dir/$name"
    digest=$(sha256sum "$asset" | cut -d' ' -f1)
    gh api --method POST \
        "https://uploads.github.com/$releases/$release_id/assets?name=$name" \
        --header 'Content-Type: application/octet-stream' --input "$asset" |
        jq -e --arg name "$name" --arg digest "sha256:$digest" \
            '.name == $name and .state == "uploaded" and .digest == $digest' >/dev/null
done

target=$(resolve_tag)
require_matching_tag "$target"
gh api --method PATCH "$releases/$release_id" \
    -F draft=false -f target_commitish="$GITHUB_SHA" -f make_latest=false |
    jq -e --arg tag "$tag" '.tag_name == $tag and .prerelease and (.draft | not)' >/dev/null
test "$(resolve_tag)" = "$GITHUB_SHA"
echo "Published qualified dev SDK for $GITHUB_SHA"
