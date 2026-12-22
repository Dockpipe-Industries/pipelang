#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Exercise both installed file routes, then request checked conversions from
# the same compiler with the exact model and library restored by settings.sh.
set -euo pipefail

source_root=$1
project=$2
controls=$3
out=$PWD
compiler="$SDK/bin/pipelang-model-viewc"
for backend in native html; do
    for format in pview pxml; do
        directory="$out/$backend-$format"
        "$SDK/bin/pipelang" bindings --project-root "$project" --entry Settings.pipe \
            --offline --cache "$out/cache" --view-backend "$backend" \
            --sdk-prefix "$SDK" --sdk-manifest "$SDK/share/pipelang-model/sdk-manifest.json" \
            --sdk-manifest-sha256 "$SDK_SHA" --model-compiler "$SDK/bin/pipelang-modelc" \
            --view-compiler "$compiler" --namespace settings_app \
            --view "$source_root/Settings.$format" --output-directory "$directory"

        other=pxml
        if [[ $format == pxml ]]; then
            other=pview
        fi
        jq -n --rawfile source "$source_root/Settings.$format" --arg backend "$backend" \
            --arg format "$format" --arg target "$other" --slurpfile model "$directory/model.json" \
            --rawfile controls "$controls" '{
                protocol: "pipelang.native-model-view.v1", source: $source, source_format: $format,
                convert_to: $target, backend: $backend, namespace: "settings_app",
                model_header: "Model.hpp", model_manifest: $model[0],
                components: {"PipeKit.Controls/Forms/Controls.pview": $controls}
            }' > "$directory/request.json"
        "$compiler" < "$directory/request.json" > "$directory/result.json"
        jq -ej 'select(.ok) | .converted_source' "$directory/result.json" > "$directory/Settings.$other"
        jq --rawfile source "$directory/Settings.$other" \
            '.source = $source | .source_format = .convert_to | del(.convert_to)' \
            "$directory/request.json" | "$compiler" > "$directory/converted.json"
        jq -e 'select(.ok)' "$directory/converted.json" >/dev/null
        jq -S 'del(.converted_source)' "$directory/result.json" > "$directory/expected.json"
        jq -S . "$directory/converted.json" | cmp "$directory/expected.json" -

        # A misspelled action, unknown theme and missing dependency must all
        # fail before the renderer or conversion output is published.
        for needle in Save FilamentDark PipeKit.Controls; do
            jq --arg needle "$needle" '.source |= (split($needle) | join("Missing"))' \
                "$directory/request.json" | "$compiler" | \
                jq -e '.ok == false and (.diagnostics | length > 0) and (has("converted_source") | not)' >/dev/null
        done
    done
    for file in model.json view.json Model.hpp ModelView.hpp expected.json; do
        cmp "$out/$backend-pview/$file" "$out/$backend-pxml/$file"
    done
    echo "Verified $backend settings parity and bidirectional conversion"
done
cmp html-pview/ModelView.pipe html-pxml/ModelView.pipe
