#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_DOCS_PROOF:?Choose a fresh absolute proof directory outside the checkout}"
: "${PIPELANG_DOCS_SDK:?Choose the installed development SDK prefix}"
: "${PIPELANG_DOCS_SDK_SHA256:?Pin the installed SDK manifest}"
: "${PIPELANG_DOCS_LLC:?Choose the absolute LLVM llc path}"
: "${PIPELANG_DOCS_LLC_SHA256:?Pin LLVM llc}"
: "${PIPELANG_DOCS_LINKER:?Choose the absolute GNU linker path}"
: "${PIPELANG_DOCS_LINKER_SHA256:?Pin the GNU linker}"
: "${PIPELANG_DOCS_CXX_RECEIPT:?Choose the build proof native-app-runtime-compiler file}"

proof=$PIPELANG_DOCS_PROOF
sdk=$PIPELANG_DOCS_SDK

if [[ "${1:-}" != --inside ]]; then
    : "${PIPELANG_NATIVE_RUNNER:?Choose the independently qualified native runner}"
    : "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the qualified native runner SHA256}"
    repo=$(pwd -P)
    case "$proof/" in
        "$repo/"*) echo 'Proof directory must be outside the checkout' >&2; exit 1 ;;
        /*) ;;
        *) echo 'Proof directory must be absolute' >&2; exit 1 ;;
    esac

    runner=$PIPELANG_NATIVE_RUNNER
    printf '%s  %s\n' "$PIPELANG_NATIVE_RUNNER_SHA256" "$runner" | sha256sum --check --strict
    mkdir "$proof"
    status=0
    "$runner" job --output "$proof/job" --estate "$proof" --timeout 240 -- \
        "$runner" unit --output "$proof/verify" --estate "$proof" --timeout 180 -- \
        /usr/bin/env PIPELANG_DOCS_PROOF="$proof" PIPELANG_DOCS_SDK="$sdk" \
        PIPELANG_DOCS_SDK_SHA256="$PIPELANG_DOCS_SDK_SHA256" PIPELANG_DOCS_CXX_RECEIPT="$PIPELANG_DOCS_CXX_RECEIPT" \
        PIPELANG_DOCS_LLC="$PIPELANG_DOCS_LLC" PIPELANG_DOCS_LLC_SHA256="$PIPELANG_DOCS_LLC_SHA256" \
        PIPELANG_DOCS_LINKER="$PIPELANG_DOCS_LINKER" PIPELANG_DOCS_LINKER_SHA256="$PIPELANG_DOCS_LINKER_SHA256" \
        /bin/bash "$repo/workflows/docs-render-smoke/assets/scripts/verify.sh" --inside "$repo" || status=$?
    if [[ -f "$proof/verify.output" ]]; then
        tail -c 6000 "$proof/verify.output"
    fi
    exit "$status"
fi

: "${CONTAINED_JOB_SLICE:?Docs renderer verification requires verified aggregate containment}"
repo=$2
assets="$repo/workflows/docs-render-smoke/assets"
cp -R "$assets/consumer" "$proof/consumer"

manifest="$sdk/share/pipelang-model/sdk-manifest.json"
native="$sdk/share/pipelang-model/native-application"
link_sdk="$proof/link-sdk"
consumer="$proof/consumer"
app="$proof/verify-renderer"

exec 3>"$proof/commands.log"
BASH_XTRACEFD=3
set -x

sha256sum --check --strict <<EOF
$PIPELANG_DOCS_LLC_SHA256  $PIPELANG_DOCS_LLC
$PIPELANG_DOCS_LINKER_SHA256  $PIPELANG_DOCS_LINKER
EOF
(
    cd "$consumer"
    sha256sum --check --strict "$assets/consumer.sha256"
) > "$proof/fixture-verification.log"
(
    cd "$consumer"
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$manifest" \
        --sha256 "$PIPELANG_DOCS_SDK_SHA256"
) > "$proof/sdk-verification.log"
sha256sum "$manifest" "$sdk/bin/pipelang" "$native/pipelang-objectc" \
    "$native/libpipelang_native_app_runtime.a" "$PIPELANG_DOCS_LLC" "$PIPELANG_DOCS_LINKER" \
    > "$proof/sdk-and-tools.sha256"
{
    git -C "$repo" rev-parse HEAD
    uname -smr
    grep '^PRETTY_NAME=' /etc/os-release
    "$sdk/bin/pipelang" --version
    "$PIPELANG_DOCS_LLC" --version
    "$PIPELANG_DOCS_LINKER" --version
} > "$proof/tool-versions.txt"

/bin/bash "$repo/workflows/native.debug/assets/scripts/stage-runtime-sdk.sh" \
    "$native/pipelang-objectc" "$native/libpipelang_native_app_runtime.a" "$link_sdk" \
    "$PIPELANG_DOCS_CXX_RECEIPT" "$sdk/bin/pipelang-sdk-tool"
cmp "$native/pipelang-objectc" "$link_sdk/pipelang-objectc"
cmp "$native/libpipelang_native_app_runtime.a" "$link_sdk/libpipelang_native_app_runtime.a"
link_hash=$(cat "$link_sdk/link-sdk.sha256")
case "$(uname -m)" in
    x86_64) target=linux-x64 ;;
    aarch64) target=linux-arm64 ;;
    *) printf "%s\n" "Unsupported Linux renderer host architecture" >&2; exit 1 ;;
esac
printf "target=%s\nexecution=native\n" "$target" >> "$proof/tool-versions.txt"
sha256sum "$link_sdk/link-sdk.json" > "$proof/link-sdk.sha256"
build=(/usr/bin/env -i PATH=/no-compiler "$sdk/bin/pipelang" build
    --target "$target" --profile release --link-sdk "$link_sdk" --link-sdk-sha256 "$link_hash"
    --llc "$PIPELANG_DOCS_LLC" --linker "$PIPELANG_DOCS_LINKER")

cd "$consumer"
/usr/bin/strace -f -qq -e trace=execve,execveat -o "$proof/direct-build.exec" \
    "${build[@]}" --project-root "$consumer" --project-entry Entry.pipe \
    --entry DocsSmoke.App.Run --output "$app"
grep -F 'pipelang-objectc"' "$proof/direct-build.exec" >/dev/null
grep -F "execve(\"$PIPELANG_DOCS_LLC\"" "$proof/direct-build.exec" >/dev/null
grep -F "execve(\"$PIPELANG_DOCS_LINKER\"" "$proof/direct-build.exec" >/dev/null
if grep -Eq 'execve\("[^"]*/(pipelang-modelc|g\+\+|c\+\+|clang(\+\+)?|cc1plus)(-[0-9]+)?"' "$proof/direct-build.exec"; then
    echo 'Unexpected C++ compilation in direct build' >&2
    exit 1
fi
readelf -h "$app" > "$proof/native-executable.txt"
sha256sum "$app" > "$proof/executable.sha256"

published="$proof/published.html"
for run in 1 2; do
    /usr/bin/env -i "$app" fixture.md "$published" > "$proof/run-$run.stdout" 2> "$proof/run-$run.stderr"
    test ! -s "$proof/run-$run.stdout"
    test ! -s "$proof/run-$run.stderr"
    cmp expected.html "$published"
    cp "$published" "$proof/run-$run.html"
done

expect_failure() {
    local name=$1 expected=$2
    shift 2
    local status=0
    /usr/bin/env -i "$app" "$@" > "$proof/$name.stdout" 2> "$proof/$name.stderr" || status=$?
    printf '%s\n' "$status" > "$proof/$name.status"
    test "$status" = 1
    test ! -s "$proof/$name.stdout"
    printf '%s\n' "$expected" | cmp - "$proof/$name.stderr"
    cmp expected.html "$published"
}

mkdir "$proof/blocked"
cp expected.html "$proof/blocked/previous.html"
expect_failure malformed 'unclosed Markdown code fence' unclosed.md "$published"
expect_failure missing file.open_failed missing.md "$published"
expect_failure no-arguments 'expected input and output paths'
expect_failure output-parent file.open_failed fixture.md "$published/child"
expect_failure output-commit file.publish_failed fixture.md "$proof/blocked"
cmp expected.html "$proof/blocked/previous.html"
test -z "$(find "$proof" -name '.pipelang-output-*' -print -quit)"
wc -c expected.html "$proof/run-1.html" "$proof/run-2.html" "$published" > "$proof/html-bytes.txt"
sha256sum expected.html "$proof/run-1.html" "$proof/run-2.html" "$published" > "$proof/html.sha256"

cxx=$(<"$PIPELANG_DOCS_CXX_RECEIPT")
runtime="$repo/sdk/pipeview/model/native"
for mode in normal sanitized; do
    flags=(-O2)
    if [[ "$mode" == sanitized ]]; then
        flags=(-O1 -g1 -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie -fno-sanitize-recover=all)
    fi

    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread "${flags[@]}" \
        -I "$sdk/include" -I "$runtime/src" "$assets/StandaloneFileOutputRuntime.cpp" \
        "$runtime/src/NativeFileOutput.cpp" -Wl,--wrap=write,--wrap=fsync,--wrap=renameat,--wrap=unlinkat \
        -o "$proof/output-$mode"
    mkdir "$proof/ownership-$mode"
    "$proof/output-$mode" "$proof/ownership-$mode"
done
printf '%s\n' 'Standalone HTML and atomic output checks passed.'
