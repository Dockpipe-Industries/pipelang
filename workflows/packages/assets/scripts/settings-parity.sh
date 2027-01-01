#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Exercise both installed file routes, then request checked conversions from
# the same compiler with the exact model and library restored by settings.sh.
set -euo pipefail

source_root=$1
project=$2
forms=$3
out=$PWD
compiler="$SDK/bin/pipelang-model-viewc"

# Earlier package versions keep their palettes inline.
sheet=/dev/null
if [[ -f "$forms/Filament.pstyle" ]]; then
    sheet="$forms/Filament.pstyle"
fi

# Convert the restored libraries independently of any application model.
for format in pview pxml; do
    other=pxml
    if [[ $format == pxml ]]; then
        other=pview
    fi
    jq -n --rawfile source "$forms/Controls.$format" --arg format "$format" --arg target "$other" '{
        protocol: "pipelang.native-model-view.v1", source_kind: "library",
        source: $source, source_format: $format, convert_to: $target
    }' > "$out/library-$format.json"
    "$compiler" < "$out/library-$format.json" | jq -ej 'select(.ok) | .converted_source' > "$out/Controls.$other"
done
jq '.source = "<Library>"' "$out/library-pxml.json" | "$compiler" | \
    jq -e '.ok == false and .diagnostics[0].code == "PMV3001"' >/dev/null
for mutation in 'maxLength="129"' 'maxLength="abc"' 'extra="unexpected"'; do
    jq --arg replacement "$mutation" '.source |= (split("maxLength=\"40\"") | join($replacement))' \
        "$out/library-pxml.json" | "$compiler" | \
        jq -e '.ok == false and (has("converted_source") | not)' >/dev/null
done

for backend in native qt html; do
    for format in pview pxml; do
        directory="$out/$backend-$format"
        # The authored fixtures import the opposite syntax. Also restore
        # the same-format pairing through the installed CLI.
        sed "s/Controls\\.pview/Controls.$format/g; s/Controls\\.pxml/Controls.$format/g" \
            "$source_root/Settings.$format" > "$out/Local.$format"
        for view in "$source_root/Settings.$format" "$out/Local.$format"; do
            destination="$directory"
            if [[ $view == "$out/Local.$format" ]]; then
                destination="$directory-local"
            fi
            "$SDK/bin/pipelang" bindings --project-root "$project" --entry Settings.pipe \
                --offline --cache "$out/cache" --view-backend "$backend" \
                --sdk-prefix "$SDK" --sdk-manifest "$SDK/share/pipelang-model/sdk-manifest.json" \
                --sdk-manifest-sha256 "$SDK_SHA" --model-compiler "$SDK/bin/pipelang-modelc" \
                --view-compiler "$compiler" --namespace settings_app \
                --view "$view" --output-directory "$destination"
        done
        for file in ModelView.hpp view.json; do
            cmp "$directory/$file" "$directory-local/$file"
        done
        if [[ $backend == html ]]; then
            cmp "$directory/ModelView.pipe" "$directory-local/ModelView.pipe"
        fi

        other=pxml
        if [[ $format == pxml ]]; then
            other=pview
        fi
        jq -n --rawfile source "$source_root/Settings.$format" --arg backend "$backend" \
            --arg format "$format" --arg target "$other" --slurpfile model "$directory/model.json" \
            --rawfile controls "$forms/Controls.$other" --rawfile filament "$sheet" '{
                protocol: "pipelang.native-model-view.v1", source: $source, source_format: $format,
                convert_to: $target, backend: $backend, namespace: "settings_app",
                model_header: "Model.hpp", model_manifest: $model[0],
                components: ({("PipeKit.Controls/Forms/Controls." + $target): $controls}
                    + (if $filament == "" then {} else {"PipeKit.Controls/Forms/Filament.pstyle": $filament} end))
            }' > "$directory/request.json"
        "$compiler" < "$directory/request.json" > "$directory/result.json"
        jq -ej 'select(.ok) | .converted_source' "$directory/result.json" > "$directory/Settings.$other"
        jq --rawfile source "$directory/Settings.$other" \
            '.source = $source | .source_format = .convert_to | del(.convert_to)' \
            "$directory/request.json" | "$compiler" > "$directory/converted.json"
        jq -e 'select(.ok)' "$directory/converted.json" >/dev/null
        jq -S 'del(.converted_source)' "$directory/result.json" > "$directory/expected.json"
        jq -S . "$directory/converted.json" | cmp "$directory/expected.json" -

        # Substitute the converted component library into the original
        # request. Import paths and package identities must stay intact.
        jq --rawfile converted "$out/Controls.$other" \
            '.components["PipeKit.Controls/Forms/Controls." + .convert_to] = $converted | del(.convert_to)' "$directory/request.json" | \
            "$compiler" | jq -S . | cmp "$directory/expected.json" -

        # A misspelled action, unknown theme and missing dependency must all
        # fail before the renderer or conversion output is published.
        for needle in Save FilamentDark PipeKit.Controls Row; do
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

# Eleven fully escaped fields exceed the former 4096-byte request limit.
# Each UTF-16 unit costs up to nine bytes on the wire. Include separators, names and action.
{
    echo 'use Kit from "PipeKit.Controls/Forms/Controls.pxml";'
    echo 'view SettingsView(model: Settings) { Column(id: "profile") {'
    for index in {0..10}; do
        printf 'Kit.Field(id: "f%d", caption: "Name", text: bind model.Name, edit: model.SetName, feedback: "status");\n' "$index"
    done
    echo 'Kit.Feedback(id: "status", message: bind model.Message);'
    echo 'Button(id: "save", label: "Save", clicked: model.Save); } }'
} > "$out/large.pview"
jq --rawfile source "$out/large.pview" '
    del(.convert_to) | .source = $source |
    .components[] |= gsub("maxLength=\"40\""; "maxLength=\"128\"")
' "$out/html-pview/request.json" | "$compiler" | \
    jq -e '.ok and (.pipe_source | contains("MaximumBodyBytes = 12728;"))' >/dev/null

# The target host needs only the generated bundle and its renderer libraries.
# Exercise the SDK export without relying on a desktop or a target toolchain.
for backend in native qt; do
    build="$out/export-$backend"
    cmake -S "$source_root" -B "$build" -DCMAKE_PREFIX_PATH="$SDK" \
        -DPIPEKIT_CACHE="$out/native-cache" -DPIPEVIEW_EXPORT_ONLY=ON \
        -DSETTINGS_BACKEND="$backend" -DSETTINGS_VIEW_FORMAT=pxml
    cmake --build "$build" --parallel 1
    bundle="$build/settings-window-pipeview/portable"
    cmp "$bundle/Model.hpp" "$out/$backend-pview/Model.hpp"
    cmp "$bundle/ModelView.hpp" "$out/$backend-pview/ModelView.hpp"
    test -s "$bundle/pipelang/model/runtime.hpp"
    if [[ $backend == native ]]; then
        for unit in Input Draw Wayland; do
            test -s "$bundle/$unit.cpp"
        done
    else
        test ! -e "$bundle/Wayland.cpp"
    fi
done
