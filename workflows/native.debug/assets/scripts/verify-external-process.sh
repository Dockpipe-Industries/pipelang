#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
sdk=$2
llc=$3
proof=$4
installed_sdk=$5
installed_manifest=$6
installed_digest=$7
assets=$(cd "$(dirname "$0")/.." && pwd -P)
cxx=$(<"$build/native-app-runtime-compiler")
sdk_tool="$installed_sdk/bin/pipelang-sdk-tool"
link_digest=$(<"$sdk/link-sdk.sha256")
object_compiler="$sdk/pipelang-objectc"
process_library="$(dirname "$installed_manifest")/libraries/processes"

"$sdk_tool" verify --prefix "$installed_sdk" --manifest "$installed_manifest" --sha256 "$installed_digest"
"$sdk_tool" verify --prefix "$sdk" --manifest "$sdk/link-sdk.json" --sha256 "$link_digest"
mkdir -p "$proof/project/src" "$proof/tool work" "$proof/ownership" "$proof/sanitizer"
cp "$assets/ExternalTools.pipe" "$proof/project/src/Entry.pipe"
cp "$PWD/examples/native/Select.pipe" "$proof/Select.pipe"
digest=$(sha256sum "$process_library/library.json" | cut -d ' ' -f 1)
jq -n --arg root "$process_library" --arg digest "$digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{root: $root, descriptor: "library.json", sha256: $digest}]
}' > "$proof/references.json"

jq -n --arg sdk "$installed_digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Processes", sdk_manifest_sha256: $sdk}]
}' > "$proof/installed-references.json"

manifest_relative=${installed_manifest#"$installed_sdk/"}
relocated="$proof/relocated SDK"
cp -a "$installed_sdk" "$relocated"

project_info() {
    local prefix=$1 manifest_hash=$2 references=$3
    env -i PATH=/no-tools "$sdk_tool" project-info --sdk-prefix "$prefix" \
        --sdk-manifest "$prefix/$manifest_relative" --sdk-manifest-sha256 "$manifest_hash" \
        --project-root "$proof/project" --source-root src --entry Entry.pipe --source-libraries "$references"
}
reject_reference() {
    local diagnostic=$1
    shift
    if project_info "$@" > "$proof/refused.output" 2> "$proof/refused.stderr"; then
        printf 'Unexpectedly admitted an installed SDK library: %s\n' "$diagnostic" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$proof/refused.stderr"
}

for prefix in "$installed_sdk" "$relocated"; do
    project_info "$prefix" "$installed_digest" "$proof/installed-references.json" > "$proof/project-info.json"
    jq -e --arg sdk "$installed_digest" --arg descriptor "$digest" '
        .project.source_libraries == [.project.source_libraries[0]] and
        (.project.source_libraries[0] |
            .name == "PipeLang.Processes" and .descriptor_sha256 == $descriptor and .sdk_manifest_sha256 == $sdk)
    ' "$proof/project-info.json" > /dev/null
done
jq '.libraries[0].sdk_library = "PipeLang.Missing"' "$proof/installed-references.json" > "$proof/missing.json"
reject_reference 'installed SDK library is missing: PipeLang.Missing' "$relocated" "$installed_digest" "$proof/missing.json"
jq --arg digest "$(printf '%064d' 0)" '.libraries[0].sdk_manifest_sha256 = $digest' \
    "$proof/installed-references.json" > "$proof/wrong-sdk.json"
reject_reference 'installed SDK manifest pin does not match source library PipeLang.Processes' \
    "$relocated" "$installed_digest" "$proof/wrong-sdk.json"

relocated_processes="$relocated/${process_library#"$installed_sdk/"}"
process_source=$(jq -r '.sources[0].path' "$relocated_processes/library.json")
printf '\n' >> "$relocated_processes/src/$process_source"
reject_reference 'installed SDK content differs from its pinned manifest' \
    "$relocated" "$installed_digest" "$proof/installed-references.json"
cp "$process_library/src/$process_source" "$relocated_processes/src/$process_source"

ambiguous="$proof/ambiguous SDK"
cp -a "$relocated" "$ambiguous"
ambiguous_processes="$ambiguous/${process_library#"$installed_sdk/"}"
cp -a "$ambiguous_processes" "$(dirname "$ambiguous_processes")/duplicate-processes"
mapfile -t roots < <(jq -r '.roots[]' "$installed_manifest")
"$sdk_tool" manifest --prefix "$ambiguous" --manifest "$ambiguous/$manifest_relative" \
    --roots "${roots[@]}" "${manifest_relative%/*}/libraries/duplicate-processes" \
    > /dev/null
ambiguous_digest=$(sha256sum "$ambiguous/$manifest_relative" | cut -d ' ' -f 1)
jq --arg sdk "$ambiguous_digest" '.libraries[0].sdk_manifest_sha256 = $sdk' \
    "$proof/installed-references.json" > "$proof/ambiguous.json"
reject_reference 'ambiguous installed SDK library identity: PipeLang.Processes' \
    "$ambiguous" "$ambiguous_digest" "$proof/ambiguous.json"

cat > "$proof/BadCollectionLiteral.pipe" <<'PIPE'
module BadCollectionLiteral;
public Class Probe {
    public static int Pick(Array<int> values) { return values.Length; }
    public static int Pick(List<int> values) { return values.Count; }
    public static int Run() { RETURN_EXPRESSION }
}
PIPE
reject_literal() {
    local body=$1 diagnostic=$2
    sed "s/RETURN_EXPRESSION/$body/" "$proof/BadCollectionLiteral.pipe" > "$proof/RejectedLiteral.pipe"
    if "$object_compiler" --target linux-x64 --entry BadCollectionLiteral.Probe.Run \
        --source "$proof/RejectedLiteral.pipe" --llc "$llc" --output "$proof/rejected.o" \
        > "$proof/refused.output" 2> "$proof/refused.stderr"; then
        printf 'Unexpectedly admitted a collection literal: %s\n' "$diagnostic" >&2
        exit 1
    fi
    grep -F "$proof/RejectedLiteral.pipe:5: $diagnostic" "$proof/refused.stderr"
    test ! -e "$proof/rejected.o"
}
reject_literal 'var missing = []; return 0;' 'collection literal requires an explicit Array<T> or List<T> target type'
reject_literal 'Array<int> wrong = ["text"]; return 0;' 'expected int, got string'
reject_literal 'return Pick([]);' 'ambiguous collection literal target type'

/usr/bin/as --64 "$assets/entry.s" -o "$proof/tool work/entry.o"
runtime="$PWD/sdk/pipeview/model/native"
fixture_sources=("$runtime/src/NativeProcess.cpp" "$assets/ExternalProcessFixture.cpp")
fixture_flags=("-Wl,--wrap=kill,--wrap=waitpid" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$runtime/include" -I "$runtime/src")
"$cxx" "${fixture_flags[@]}" -O2 "${fixture_sources[@]}" -o "$proof/child"
(cd "$proof/ownership" && "$proof/child")
"$cxx" "${fixture_flags[@]}" -O1 -g1 -fno-omit-frame-pointer -fno-pie -no-pie \
    -fsanitize=address,undefined "${fixture_sources[@]}" -o "$proof/child-sanitized"
(cd "$proof/sanitizer" && ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$proof/child-sanitized")
printf '%s\n' 'Normal and sanitized process ownership checks passed.'

for profile in debug release; do
    prefix=$installed_sdk
    if [[ $profile == release ]]; then
        prefix=$relocated
    fi
    app="$proof/runner-$profile"
    "$object_compiler" --executable --target linux-x64 --profile "$profile" --entry NativeProof.ExternalTools.Runner.Run \
        --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/installed-references.json" \
        --sdk-prefix "$prefix" --sdk-manifest "$prefix/$manifest_relative" --sdk-manifest-sha256 "$installed_digest" \
        --llc "$llc" --linker /usr/bin/ld --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$app"
    env -i PATH=/no-tools PIPELANG_EXPECTED_CWD="$proof/tool work" "$app" "$proof/tool work" "$sdk_tool" \
        "$installed_sdk" "$installed_manifest" "$installed_digest" "$object_compiler" "$llc" \
        "$proof/Select.pipe" "$assets/UnboundToolCall.pipe" "$proof/child"
    test -x "$proof/tool work/selected tool"
    test ! -e "$proof/tool work/refused.o"
    rm "$proof/tool work/selected tool" "$proof/tool work/select.o"
    printf '%s\n' "$profile standalone runner passed SDK verification, compile, link, execution and compiler rejection."

    cancellation_object="$proof/cancellation-$profile.o"
    "$object_compiler" --target linux-x64 --profile "$profile" --entry NativeProof.ExternalTools.CancellationProbe.Run \
        --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
        --host-symbol proof_process_cancellation --llc "$llc" --output "$cancellation_object"
    "$cxx" -std=c++20 -O2 -pthread -Wall -Wextra -Wpedantic -Werror -I "$runtime/include" \
        "$assets/ExternalProcessCancellation.cpp" "$cancellation_object" "$sdk/libpipelang_native_app_runtime.a" \
        -o "$proof/cancellation-$profile"
    mkdir "$proof/cancellation-$profile.work"
    "$proof/cancellation-$profile" "$proof/child" "$proof/cancellation-$profile.work"
    printf '%s\n' "$profile hosted PipeLang probe passed live caller cancellation."

done

{
    git rev-parse HEAD
    printf 'installed manifest %s\nlink manifest %s\n' "$installed_digest" "$link_digest"
    sha256sum "$object_compiler" "$sdk_tool" "$llc" /usr/bin/ld
} > "$proof/inputs.txt"

managed_project="$proof/managed-project"
mkdir -p "$managed_project/src" "$proof/managed work"
cp "$assets/ManagedProcesses.pipe" "$managed_project/src/Entry.pipe"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -O2 -pthread \
    "$assets/ManagedProcessListener.cpp" -o "$proof/managed-listener"
"$object_compiler" --executable --target linux-x64 --profile release --entry NativeProof.ManagedProcesses.Probe.Run \
    --project-root "$managed_project" --project-entry Entry.pipe --source-libraries "$proof/installed-references.json" \
    --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest_relative" --sdk-manifest-sha256 "$installed_digest" \
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$proof/managed-runner"
env -i PIPELANG_PARENT_ONLY=synthetic "$proof/managed-runner" "$proof/managed-listener" "$proof/managed work"
printf '%s\n' 'Installed managed process proof passed two live loopback requests and teardown.'

"$object_compiler" --executable --target linux-x64 --profile release \
    --entry NativeProof.ManagedProcesses.Probe.VerifyStopDiagnostics \
    --project-root "$managed_project" --project-entry Entry.pipe --source-libraries "$proof/installed-references.json" \
    --sdk-prefix "$relocated" --sdk-manifest "$relocated/$manifest_relative" --sdk-manifest-sha256 "$installed_digest" \
    --llc "$llc" --linker /usr/bin/ld --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$proof/stop-diagnostics"
truncate -s 1048576 "$proof/full-block"
for mode in available full; do
    "$proof/stop-diagnostics" "$proof/managed-listener" "$proof/managed work" "$proof/full-block" "$mode"
done
printf '%s\n' 'Installed Process.Stop preserved cleanup status at the diagnostic storage limit.'

"$object_compiler" --target linux-x64 --profile debug --entry NativeProof.ManagedProcesses.CancellationProbe.Run \
    --project-root "$managed_project" --project-entry Entry.pipe --source-libraries "$proof/references.json" \
    --host-symbol proof_process_cancellation --llc "$llc" --output "$proof/managed-cancellation.o"
"$cxx" -std=c++20 -O2 -pthread -Wall -Wextra -Wpedantic -Werror -I "$runtime/include" \
    "$assets/ExternalProcessCancellation.cpp" "$proof/managed-cancellation.o" "$sdk/libpipelang_native_app_runtime.a" \
    -o "$proof/managed-cancellation"
mkdir "$proof/managed-cancellation.work"
"$proof/managed-cancellation" "$proof/child" "$proof/managed-cancellation.work"
printf '%s\n' 'Hosted PipeLang managed readiness observed live caller cancellation and reaped its child.'
