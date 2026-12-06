#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_ANALYZER_PROOF:?Select a fresh proof directory outside the checkout}"
: "${PIPELANG_ANALYZER_SDK:?Select the installed SDK}"
: "${PIPELANG_NATIVE_RUNNER:?Select the qualified native containment runner}"
: "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the containment runner}"

proof=$PIPELANG_ANALYZER_PROOF
sdk=$PIPELANG_ANALYZER_SDK
runner=$PIPELANG_NATIVE_RUNNER
tool="$sdk/bin/pipelang-sdk-tool"
fixture="$PWD/workflows/test/assets/analyzer"
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
if [[ ${1:-} != --inside ]]; then
    for path in "$proof" "$sdk" "$runner"; do
        [[ "$path" == /* && "$(realpath -m "$path")" == "$path" ]]
    done
    [[ "$proof/" != "$PWD/"* && "$(uname -s)/$(uname -m)" == Linux/x86_64 ]]
    printf '%s  %s\n' "$PIPELANG_NATIVE_RUNNER_SHA256" "$runner" | sha256sum --check --status
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 100 -- \
        "$runner" unit --output "$proof/verify" --estate "$proof" --timeout 60 -- \
        /usr/bin/env PIPELANG_ANALYZER_PROOF="$proof" PIPELANG_ANALYZER_SDK="$sdk" \
        PIPELANG_NATIVE_RUNNER="$runner" PIPELANG_NATIVE_RUNNER_SHA256="$PIPELANG_NATIVE_RUNNER_SHA256" \
        /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?Analyzer proof requires native containment}"
pin=$(sha256sum "$manifest" | cut -d ' ' -f 1)
"$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
jq -n --arg pin "$pin" '{protocol:"pipelang.source-library-references.v1",
    libraries:[{sdk_library:"PipeLang.Processes",sdk_manifest_sha256:$pin}]}' > "$proof/references.json"
for report in findings repeat; do
    "$tool" analyze --project-root "$fixture" --project-entry Entry.pipe --repository-root "$PWD" \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
        --sdk-manifest-sha256 "$pin" --output "$proof/$report.sarif"
done
cmp "$proof/findings.sarif" "$proof/repeat.sarif"

(
    repository=$PWD
    cd "$proof"
    "$tool" analyze --project-root "$fixture" --project-entry Entry.pipe --repository-root "$repository" \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
        --sdk-manifest-sha256 "$pin" --output basename.sarif
    cmp "$proof/findings.sarif" basename.sarif
    if "$tool" analyze --project-root "$fixture" --project-entry Missing.pipe --repository-root "$repository" \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
        --sdk-manifest-sha256 "$pin" --output basename.sarif > "$proof/failed-refresh.log" 2>&1; then
        echo 'Analysis unexpectedly succeeded for a missing project entry.' >&2
        exit 1
    fi
    grep -Fq 'project entry was not discovered' "$proof/failed-refresh.log"
    cmp "$proof/findings.sarif" basename.sarif
)

prefix=workflows/test/assets/analyzer/src
for file in Entry.pipe Worker.pipe; do
    awk -v uri="$prefix/$file" '/\/\/ expect / { print uri ":" NR }' "$fixture/src/$file"
done | LC_ALL=C sort > "$proof/expected"
jq -e '
    .version == "2.1.0" and .runs[0].automationDetails.id == "pipelang/native-analysis"
    and all(.runs[0].results[];
        .ruleId == "PL1001" and .locations[0].physicalLocation.region.startColumn > 0
        and .relatedLocations[0].physicalLocation.region.startLine > 0)
' "$proof/findings.sarif" > /dev/null
jq -er '
    .runs[0].results[].locations[0].physicalLocation | "\(.artifactLocation.uri):\(.region.startLine)"
' "$proof/findings.sarif" | LC_ALL=C sort > "$proof/actual"
cmp "$proof/expected" "$proof/actual"

# Keep review regressions separate from the report uploaded to Code Scanning.
"$tool" analyze --project-root "$fixture/regressions" --project-entry Entry.pipe --repository-root "$PWD" \
    --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
    --sdk-manifest-sha256 "$pin" --output "$proof/regressions.sarif"
regression_prefix=workflows/test/assets/analyzer/regressions/src
for file in "$fixture"/regressions/src/*.pipe; do
    awk -v uri="$regression_prefix/${file##*/}" '
        /\/\/ expect missing/ { print uri ":" NR ":missing" }
        /\/\/ expect unchecked/ { print uri ":" NR ":unchecked" }
    ' "$file"
done | LC_ALL=C sort > "$proof/regressions-expected"
jq -er '
    .runs[0].results[] |
    (if (.message.text | contains("without an attempt")) then "missing" else "unchecked" end) as $problem |
    .locations[0].physicalLocation | "\(.artifactLocation.uri):\(.region.startLine):\($problem)"
' "$proof/regressions.sarif" | LC_ALL=C sort > "$proof/regressions-actual"
cmp "$proof/regressions-expected" "$proof/regressions-actual"

launch_line=$(awk '/\/\/ expect missing cross-file/ { print NR }' "$fixture/regressions/src/Entry.pipe")
related_line=$(awk '/\/\/ expect related/ { print NR }' "$fixture/regressions/src/Entry.pipe")
jq -e --arg uri "$regression_prefix/Entry.pipe" --argjson launch "$launch_line" --argjson related "$related_line" '
    any(.runs[0].results[];
        .locations[0].physicalLocation.artifactLocation.uri == $uri and
        .locations[0].physicalLocation.region.startLine == $launch and
        .relatedLocations[0].physicalLocation.artifactLocation.uri == $uri and
        .relatedLocations[0].physicalLocation.region.startLine == $related)
' "$proof/regressions.sarif" > /dev/null

if "$tool" analyze --project-root "$fixture" --project-entry Entry.pipe --repository-root "$proof" \
    --source-libraries "$proof/references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
    --sdk-manifest-sha256 "$pin" --output "$proof/outside.sarif" > "$proof/outside.log" 2>&1; then
    echo 'Analyzer accepted a source path outside the report root.' >&2
    exit 1
fi
grep -Fq 'project source is outside --repository-root' "$proof/outside.log"
test ! -e "$proof/outside.sarif"

library="$fixture/dependency/library"
client="$fixture/dependency/client"
source_pin=$(sha256sum "$library/src/Worker.pipe" | cut -d ' ' -f 1)
# Keep the descriptor outside the checkout along with other proof artifacts.
cp -R "$library" "$proof/library"
jq -n --arg pin "$source_pin" '{
    protocol:"pipelang.source-library.v1", name:"NativeProof.AnalyzerLibrary", version:"1",
    source_root:"src", sources:[{path:"Worker.pipe", sha256:$pin}]
}' > "$proof/library/library.json"
descriptor_pin=$(sha256sum "$proof/library/library.json" | cut -d ' ' -f 1)
jq --arg root "$proof/library" --arg pin "$descriptor_pin" \
    '.libraries += [{root:$root, descriptor:"library.json", sha256:$pin}]' \
    "$proof/references.json" > "$proof/dependency-references.json"
cp -R "$client" "$proof/client"
dependency_report() {
    "$tool" analyze --project-root "$proof/client" --project-entry Entry.pipe --repository-root "$1" \
        --source-libraries "$proof/dependency-references.json" --sdk-prefix "$sdk" --sdk-manifest "$manifest" \
        --sdk-manifest-sha256 "$pin" --output "$2"
}
dependency_report "$proof" "$proof/dependency.sarif"
library_line=$(awk '/\/\/ expect missing/ { print NR }' "$library/src/Worker.pipe")
jq -e --argjson line "$library_line" '
    .runs[0].results | length == 1 and
    .[0].locations[0].physicalLocation.artifactLocation.uri == "library/src/Worker.pipe" and
    .[0].locations[0].physicalLocation.region.startLine == $line
' "$proof/dependency.sarif" > /dev/null
if dependency_report "$proof/client" "$proof/external-library.sarif" > "$proof/external-library.log" 2>&1; then
    echo 'Analysis unexpectedly succeeded with an external library finding.' >&2
    exit 1
fi
grep -Fq 'PL1001 finding in source library outside --repository-root: libraries/NativeProof.AnalyzerLibrary/Worker.pipe' \
    "$proof/external-library.log"
test ! -e "$proof/external-library.sarif"
printf '%s\n' 'PipeLang managed cleanup SARIF matched the authored findings across two runs.'
