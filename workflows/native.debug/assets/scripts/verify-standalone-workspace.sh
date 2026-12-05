#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

build=$1
sdk=$2
llc=$3
proof=$4
cli=$5
installed_sdk=$6
installed_manifest=$7
installed_digest=$8
assets=$(cd "$(dirname "$0")/.." && pwd -P)
runtime="$PWD/sdk/pipeview/model/native"
cxx=$(<"$build/native-app-runtime-compiler")
link_digest=$(<"$sdk/link-sdk.sha256")
sdk_tool="$installed_sdk/bin/pipelang-sdk-tool"

scratch="$proof/scratch with spaces"
caller="$scratch/caller-owned"
install -d -m 0700 "$scratch" "$proof/normal" "$proof/sanitizer"
mkdir -p "$proof/project/src" "$caller"
cp "$assets/StandaloneWorkspace.pipe" "$proof/project/src/Entry.pipe"
printf '%s' 'previous caller data' > "$caller/keep"
cp "$caller/keep" "$proof/keep.expected"

package_source="$proof/package-source"
package_directory=workflows/workspace-proof
mkdir -p "$package_source/$package_directory"
printf 'schema: 1\nkind: workflow\nname: workspace-proof\nversion: 1.0.0\n' > "$package_source/$package_directory/package.yml"
cat > "$package_source/$package_directory/config.yml" <<'CONFIG'
name: workspace-proof
steps:
  - kind: host
    cmd: printf workspace-package
CONFIG
LC_ALL=C tar --format=ustar --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=0644 \
    -C "$package_source" -cf - "$package_directory/package.yml" "$package_directory/config.yml" \
    | gzip -n > "$caller/fixture-package.tar.gz"

"$sdk_tool" verify --prefix "$installed_sdk" --manifest "$installed_manifest" --sha256 "$installed_digest"
"$sdk_tool" verify --prefix "$sdk" --manifest "$sdk/link-sdk.json" --sha256 "$link_digest"
jq -n --arg sdk "$installed_digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Processes", sdk_manifest_sha256: $sdk}]
}' > "$proof/references.json"
project_options=(
    --project-root "$proof/project" --project-entry Entry.pipe --source-libraries "$proof/references.json"
    --sdk-prefix "$installed_sdk" --sdk-manifest "$installed_manifest" --sdk-manifest-sha256 "$installed_digest"
)
"$cli" build --target linux-x64 --profile release --entry NativeProof.StandaloneWorkspace.App.Run \
    "${project_options[@]}" --llc "$llc" --linker /usr/bin/ld \
    --link-sdk "$sdk" --link-sdk-sha256 "$link_digest" --output "$proof/workspace"

assert_preserved() {
    test "$(find "$scratch" -mindepth 1 -maxdepth 1 -printf '%f\n')" = caller-owned
    cmp "$proof/keep.expected" "$caller/keep"
    printf '%s  %s\n' c23abcfbaa392e555e9de03cdc63056026147db9b886b838ba88f7a60b1ea236 \
        "$caller/fixture-package.tar.gz" | sha256sum --check --status
}
for mode in success setup-failure assertion-failure cleanup-failure; do
    status=0
    timeout 10 "$proof/workspace" "$scratch" "$mode" "$assets/scripts/stage-workspace-child.sh" \
        "$caller/fixture-package.tar.gz" "$caller" > "$proof/$mode.stdout" 2> "$proof/$mode.stderr" || status=$?
    case "$mode" in
        success)
            test "$status" -eq 0
            test "$(cat "$proof/$mode.stdout")" = 42
            ;;
        setup-failure)
            test "$status" -eq 1
            test "$(cat "$proof/$mode.stderr")" = "workspace.child_exists"
            ;;
        assertion-failure)
            test "$status" -eq 1
            test "$(cat "$proof/$mode.stderr")" = "adapter state assertion failed"
            ;;
        cleanup-failure)
            test "$status" -eq 1
            test "$(cat "$proof/$mode.stderr")" = "adapter state assertion failed | cleanup workspace.cleanup_depth_limit"
            failed_workspaces=("$scratch"/pipelang-*)
            test "${#failed_workspaces[@]}" -eq 1
            test -d "${failed_workspaces[0]}"
            mv -- "${failed_workspaces[0]}" "$proof/retained-cleanup-failure"
            ;;
    esac
    assert_preserved
done

"$sdk/pipelang-objectc" --target linux-x64 --profile release --entry NativeProof.StandaloneWorkspace.CancellationProbe.Run \
    "${project_options[@]}" --host-symbol proof_workspace_cancellation --llc "$llc" --output "$proof/cancellation.o"
flags=(-std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$runtime/include" -I "$runtime/src")
"$cxx" "${flags[@]}" -O2 "$assets/WorkspaceCancellation.cpp" "$proof/cancellation.o" \
    "$sdk/libpipelang_native_app_runtime.a" -o "$proof/cancellation"
timeout 5 "$proof/cancellation" "$scratch"
assert_preserved

ownership_sources=("$assets/WorkspaceOwnership.cpp" "$runtime/src/NativeWorkspace.cpp")
"$cxx" "${flags[@]}" -O2 "${ownership_sources[@]}" -o "$proof/ownership"
timeout 5 "$proof/ownership" "$proof/normal"
"$cxx" "${flags[@]}" -O1 -g1 -fno-omit-frame-pointer -fno-pie -no-pie -fsanitize=address,undefined \
    "${ownership_sources[@]}" -o "$proof/ownership-sanitized"
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    timeout 8 "$proof/ownership-sanitized" "$proof/sanitizer"

sha256sum "$cli" "$sdk/pipelang-objectc" "$sdk/link-sdk.json" "$installed_manifest" "$caller/fixture-package.tar.gz" \
    > "$proof/inputs.sha256"
