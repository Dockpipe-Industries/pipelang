#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
serve=$1
storage=$2
out=$3
mkdir "$out"
for library in serve http s3; do
    case "$library" in
        serve) source="$serve/src/Client" ;;
        http) source="$serve/native-client/src" ;;
        s3) source="$storage/packages/PipeLang.Storage.S3/src" ;;
    esac
    mkdir -p "$out/$library/src"
    cp -- "$source/"*.pipe "$out/$library/src/"
    if [[ $library == s3 ]]; then
        (
            cd "$out/s3/src"
            sha256sum -- *.pipe | jq -Rsc '
                split("\n") | map(select(length > 0) | split("  ") | {path: .[1], sha256: .[0]}) |
                {protocol:"pipelang.source-library.v1", name:"PipeLang.Storage.S3",
                 version:"0.1.0", source_root:"src", sources:.}'
        ) > "$out/s3/library.json"
    else
        cp -- "$source/library.json" "$out/$library/"
    fi
done
(
    cd "$out"
    sha256sum -- serve/library.json s3/library.json http/library.json | jq -Rs '
        split("\n") | map(select(length > 0) | split("  ") |
            {root:(.[1] | split("/")[0]), descriptor:"library.json", sha256:.[0]}) |
        {protocol:"pipelang.source-library-references.v1", libraries:.}' > references.json
    # GNU tar 1.34 and 1.35 disagree on unused device fields in ustar headers.
    tar --format=gnu --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner \
        --mode='u=rwX,go=rX' -cf ../sources.tar references.json http serve s3
)
