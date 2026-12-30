#!/usr/bin/env bash
# No credentials or network. Exercise the same helpers as the hosted workflow.
set -euo pipefail
scripts="$PWD/workflows/test/assets/scripts"
routing="$PWD/workflows/check/assets/scripts/manual-action-only.sh"
local_inputs="$PWD/workflows/check/assets/scripts/local-package-inputs.cmake"
workspace=$(mktemp -d)
trap 'rm -rf -- "$workspace"' EXIT

# Require the negative case to fail before continuing.
reject() {
    if "$@" > "$workspace/unexpected.log" 2>&1; then
        printf 'Unexpected acceptance: %s\n' "$*" >&2
        exit 1
    fi
}

cmake -P workflows/check/assets/scripts/provider-targets.cmake
shard_guard=workflows/check/assets/scripts/verify-fixture-shards.sh
bash "$shard_guard"
mkdir "$workspace/workflows"
cp .github/workflows/ci{,-posix,-windows}.yml "$workspace/workflows/"
for missing in "debugger/verified.txt" '"windows-arm64"]' "workflows/test/openapi.yml" "workflows/release/exchange.yml" \
        "workflows/release/settings.yml" "shell: powershell"; do
    grep -Fv "$missing" .github/workflows/ci.yml > "$workspace/workflows/ci.yml"
    reject bash "$shard_guard" "$workspace/workflows"
done
for file in ci ci-posix ci-windows; do
    sed 's/injection/unknown/g' ".github/workflows/$file.yml" > "$workspace/workflows/$file.yml"
    reject bash "$shard_guard" "$workspace/workflows"
    cp ".github/workflows/$file.yml" "$workspace/workflows/"
done

# Check every binary format and reject a correct format with the wrong CPU.
cat > "$workspace/check-machine.cmake" <<'EOF_MACHINE'
include("${HELPER}")
require_native_machine("${BINARY}" "${TARGET}")
EOF_MACHINE
check_machine() {
    cmake "-DHELPER=$PWD/workflows/check/assets/scripts/native-machine.cmake" \
        "-DBINARY=$workspace/program" "-DTARGET=$1" -P "$workspace/check-machine.cmake"
}
for cpu in x64 arm64; do
    if [[ $cpu == x64 ]]; then
        other=arm64
        elf='\x3e\x00'
        mach='\x07\x00\x00\x01'
        pe='\x64\x86'
    else
        other=x64
        elf='\xb7\x00'
        mach='\x0c\x00\x00\x01'
        pe='\x64\xaa'
    fi
    printf '\x7fELF\x02\x01%012d%b' 0 "$elf" > "$workspace/program"
    check_machine "linux-$cpu"
    reject check_machine "linux-$other"
    printf '\xcf\xfa\xed\xfe%b' "$mach" > "$workspace/program"
    check_machine "macos-$cpu"
    reject check_machine "macos-$other"
    printf 'MZ%058d\x40\x00\x00\x00PE\x00\x00%b' 0 "$pe" > "$workspace/program"
    check_machine "windows-$cpu"
    reject check_machine "windows-$other"
done
reject check_machine linux-x64
reject check_machine unknown-x64
# ELF64 RISC-V LP64D with and without compressed instructions.
for flags in 04 05 00 02 06 0c; do
    printf '\x7fELF\x02\x01%012d\xf3\x00%028d%b\x00\x00\x00%012d' 0 0 "\\x$flags" 0 > "$workspace/program"
    if [[ $flags == 04 || $flags == 05 ]]; then
        check_machine linux-riscv64
        reject check_machine linux-x64
        reject check_machine linux-arm64
    else
        reject check_machine linux-riscv64
    fi
done
printf '\x7fELF\x02\x01%012d\xf3\x00' 0 > "$workspace/program"
reject check_machine linux-riscv64

# Exercise the real bootstrap admission without downloading or executing a CLI.
# A pre-existing output directory stops an admitted fixture before extraction.
lock_root="$workspace/coordinator"
mkdir -p "$lock_root/tooling"
cp tooling/bootstrap-dockpipe.cmake "$lock_root/tooling/"
cp dockpipe.config.json "$lock_root/"
check_lock() {
    local expected=$1
    if cmake "-DOUTPUT_DIRECTORY=$lock_root" "-DARCHIVE=$lock_root/absent" \
        -P "$lock_root/tooling/bootstrap-dockpipe.cmake" >"$lock_root/check.log" 2>&1; then
        echo "Bootstrap wrote to a pre-existing directory" >&2
        exit 1
    fi
    grep -Fq "$expected" "$lock_root/check.log"
}
cp dockpipe.lock.json "$lock_root/"
check_lock 'Use a fresh output directory'
# Synthetic metadata only. The output guard prevents downloads and execution.
jq '.dockpipe.artifacts["linux/riscv64"] = .dockpipe.artifacts["linux/amd64"]' \
    dockpipe.lock.json > "$lock_root/dockpipe.lock.json"
check_lock 'Linux RISC-V cannot reuse'
jq '.dockpipe.artifacts["linux/riscv64"] = (.dockpipe.artifacts["linux/amd64"] |
    .url += ".fixture" | .executable_sha256 = ("b" * 64) | .sha256 = ("c" * 64))' \
    dockpipe.lock.json > "$lock_root/dockpipe.lock.json"
check_lock 'Use a fresh output directory'
jq 'del(.dockpipe.artifacts["linux/arm64"])' "$lock_root/dockpipe.lock.json" > "$lock_root/missing.json"
cp "$lock_root/missing.json" "$lock_root/dockpipe.lock.json"
check_lock 'require all six native targets'
jq 'del(.dockpipe.artifacts["windows/arm64"])' dockpipe.lock.json > "$lock_root/dockpipe.lock.json"
echo >> "$lock_root/dockpipe.lock.json"
check_lock 'require all six native targets'
jq '.dockpipe.artifacts["windows/arm64"] = .dockpipe.artifacts["windows/amd64"]' \
    dockpipe.lock.json > "$lock_root/dockpipe.lock.json"
check_lock 'cannot reuse the x64 coordinator'
jq '.dockpipe.artifacts["windows/arm64"] = .dockpipe.artifacts["windows/amd64"] |
    .dockpipe.artifacts["windows/arm64"].executable_sha256 = ("a" * 64)' \
    dockpipe.lock.json > "$lock_root/dockpipe.lock.json"
check_lock 'cannot reuse the x64 coordinator'
(
    source workflows/packages/assets/scripts/independent-target.sh
    select_independent_target "Linux x86_64" x86_64
    test "$target" = linux-x64
    test "$configuration" = linux-x86_64
    select_independent_target "Linux aarch64" aarch64
    test "$target" = linux-arm64
    test "$configuration" = linux-aarch64
    reject select_independent_target "Linux x86_64" aarch64
    reject select_independent_target "Linux aarch64" x86_64
    select_independent_target "Linux riscv64" riscv64
    test "$target" = linux-rv64gc-hosted
    test "$configuration" = linux64-riscv64
    reject select_independent_target "Linux riscv64" aarch64
    reject select_independent_target "Linux aarch64" riscv64
    reject select_independent_target "Linux riscv32" riscv64
    reject select_independent_target "Darwin x86_64" x86_64
)
GITHUB_STEP_SUMMARY="$workspace/synthetic-summary" bash workflows/check/assets/scripts/portable-fixture-contracts.sh
(
    export GITHUB_STEP_SUMMARY="$workspace/disk-summary"
    proof="$workspace/disk"
    mkdir "$proof"
    report=workflows/disk/assets/scripts/native-job.cmake
    for RUNNER_OS in Linux macOS Windows; do
        for RUNNER_ARCH in X64 ARM64; do
            export RUNNER_OS RUNNER_ARCH
            entry=native-toolchain.sh
            if [ "$RUNNER_OS" = Windows ]; then
                entry=windows.ps1
            fi
            jq -n --arg script "/workflows/build/assets/scripts/$entry" '{
                protocol: "pipelang.contained-execution.v1", outcome: "completed",
                command: [$script, "--inside"], estate_limit_bytes: 8589934592,
                peak_allocated_bytes: 1234, allocated_bytes: 1000
            }' > "$proof/job.json"
            cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
            reject cmake -DPROFILE=package "-DPROOF=$proof" -P "$report"
        done
    done
    mv "$proof/job.json" "$workspace/valid-disk"
    export RUNNER_OS=Windows PIPELANG_DISK_SHARED=false
    check_windows_budget() {
        local profile=$1 arch=$2 owner=$3 peak=$4 retained=$5
        export RUNNER_ARCH="$arch"
        jq --arg owner "$owner" --argjson peak "$peak" --argjson retained "$retained" '
            .command = ["/workflows/" + $owner + "/assets/scripts/windows.ps1", "--inside"] |
            .peak_allocated_bytes = ($peak * 1048576) |
            .allocated_bytes = ($retained * 1048576)
        ' "$workspace/valid-disk" > "$workspace/windows-limit"
        cp "$workspace/windows-limit" "$proof/job.json"
        cmake "-DPROFILE=$profile" "-DPROOF=$proof" -P "$report"
        for counter in peak_allocated_bytes allocated_bytes; do
            jq --arg counter "$counter" '.[$counter] += 1' "$workspace/windows-limit" > "$proof/job.json"
            reject cmake "-DPROFILE=$profile" "-DPROOF=$proof" -P "$report"
            grep -Fq 'exceeded budget' "$workspace/unexpected.log"
        done
    }
    check_windows_budget native X64 build 448 384
    check_windows_budget native ARM64 build 416 352
    check_windows_budget package X64 release 512 320
    check_windows_budget package ARM64 release 480 288
    export RUNNER_OS=Linux RUNNER_ARCH=ARM64 PIPELANG_DISK_SHARED=false
    jq '.command = ["/workflows/build/assets/scripts/native-toolchain.sh", "--inside"]
        | .peak_allocated_bytes = (640 * 1048576)
        | .allocated_bytes = (576 * 1048576)' "$workspace/valid-disk" > "$proof/job.json"
    cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
    cp "$proof/job.json" "$workspace/exact-budget"
    for counter in peak_allocated_bytes allocated_bytes; do
        jq --arg counter "$counter" '.[$counter] += 1' "$workspace/exact-budget" > "$proof/job.json"
        reject cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
        grep -Fq 'exceeded budget' "$workspace/unexpected.log"
        PIPELANG_DISK_SHARED=true cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
    done
    mv "$proof/job.json" "$workspace/over-budget"
    export RUNNER_OS=Windows
    reject cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
    for mutation in 'del(.allocated_bytes)' '.allocated_bytes = 1235' '.peak_allocated_bytes = 8589934593' \
            '.estate_limit_bytes += 1' '.outcome = "cancelled"' '.peak_allocated_bytes = "1234"'; do
        jq "$mutation" "$workspace/valid-disk" > "$proof/job.json"
        reject cmake -DPROFILE=native "-DPROOF=$proof" -P "$report"
    done
)
(
    . "$scripts/sanitizer-trace-policy.sh"
    proof="$workspace/sanitizer"
    mkdir "$proof"
    cp /usr/bin/true "$proof/test"
    ln -s /usr/bin "$proof/redirect"
    asan=ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
    ubsan=UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
    require_sanitizer_command /usr/bin/env "$asan" "$ubsan" "$proof/test"
    reject require_sanitizer_command /usr/bin/env "$asan" "$ubsan" "$proof/redirect/true"
    reject require_sanitizer_command /usr/bin/env "$asan" "$ubsan" /usr/bin/true
    reject require_sanitizer_command /usr/bin/env ASAN_OPTIONS=detect_leaks=0 "$ubsan" "$proof/test"
    reject require_sanitizer_command /usr/bin/env "$asan" "$proof/test"
)
grep -Fq "executed cases, zero missing" "$workspace/synthetic-summary"
# A receipt must include all relocated consumers and their exact SDK.
probe_root="$workspace/probes"
probe_checker=workflows/release/assets/scripts/verify-installed-probes.cmake
mkdir -p "$probe_root/relocated-sdk/share/pipelang-model" "$probe_root/libraries"
manifest="$probe_root/relocated-sdk/share/pipelang-model/sdk-manifest.json"
echo fixture > "$manifest"
hash=$(sha256sum < "$manifest" | cut -d' ' -f1)
for name in sdk-manifest.json signing files file-probe networking tcp-probe interop/debug interop/release \
        hosted-observation-debug hosted-observation-release evaluation-debug evaluation-release fold-reference fold-debug fold-release \
        peers-debug peers-release byte-lifetime-debug byte-lifetime-release root-release-debug root-release-release \
        interop/borrowed-debug interop/borrowed-release interop/operation-debug interop/operation-release \
        interop/provider-debug/consumer interop/provider-release/consumer \
        encoding docs-renderer resolver-recovery workspace-ownership workspace-consumer/installed-consumer \
        workspace-consumer/portable-workspace stream-consumer/portable-file-streams; do
    printf '%s  %s\n' "$hash" "$name"
done > "$workspace/complete"
receipt="$probe_root/libraries/qualified.sha256"
cp "$workspace/complete" "$receipt"
application="$probe_root/application"
mkdir -p "$application/native profiles" "$application/moved"
{
    printf '%s  sdk-manifest.json\n' "$hash"
    for name in checked-debug checked-release cancellation-debug cancellation-release loop-debug loop-release \
            Standalone Select CollectionsAsync SuspendingCollections application; do
        if [ "$name" = application ]; then
            cp "$manifest" "$application/moved/sample"
        else
            cp "$manifest" "$application/native profiles/$name"
        fi
        printf '%s  %s\n' "$hash" "$name"
    done
} > "$workspace/examples"
for mutation in '/SuspendingCollections/d' '/Select/p' '1s/^./00/' '2s/^./z/'; do
    sed "$mutation" "$workspace/examples" > "$application/examples.sha256"
    reject cmake "-DPROOF=$probe_root" -P "$probe_checker"
done
cp "$workspace/examples" "$application/examples.sha256"
timings="$probe_root/libraries/evaluation-times.tsv"
for profile in reference debug release; do
    printf 'linux-x64\tfold-%s\t15000\n' "$profile"
done > "$workspace/timings"
for mutation in '/fold-release/d' '/fold-reference/p' '/fold-debug/s/linux-x64/windows-x64/' 's/15000/0/'; do
    sed "$mutation" "$workspace/timings" > "$timings"
    reject cmake "-DPROOF=$probe_root" -P "$probe_checker"
done
cp "$workspace/timings" "$timings"
cmake "-DPROOF=$probe_root" -P "$probe_checker"
# Replay the desktop receipt shape on Linux without needing a Mach-O linker.
apple_checker="$workspace/apple-receipt.cmake"
printf 'set(CMAKE_HOST_APPLE TRUE)\ninclude("%s")\n' "$PWD/$probe_checker" > "$apple_checker"
reject cmake "-DPROOF=$probe_root" -P "$apple_checker"
grep -Fq 'shared/files;shared/networking' "$workspace/unexpected.log"
printf '%s  shared/files\n' "$hash" >> "$receipt"
reject cmake "-DPROOF=$probe_root" -P "$apple_checker"
grep -Fq 'shared/networking' "$workspace/unexpected.log"
printf '%s  shared/networking\n' "$hash" >> "$receipt"
cmake "-DPROOF=$probe_root" -P "$apple_checker"
cp "$workspace/complete" "$receipt"
for mutation in '/signing/d' '/signing/p' '/evaluation-release/d' '/hosted-observation-debug/d' '/hosted-observation-release/d' '/resolver-recovery/d' '/docs-renderer/d' '/encoding/d' '/workspace-ownership/p' '/portable-file-streams/d' '1s/^./00/' '2s/^./z/'; do
    sed "$mutation" "$workspace/complete" > "$receipt"
    reject cmake "-DPROOF=$probe_root" -P "$probe_checker"
done

# Reuse the producer checks from the composite action used by CI and release.
awk '
    /- name: Require distinct successful SDK producers/ { selected = 1 }
    selected && /run: \|/ { copying = 1; next }
    copying && /^    - name:/ { exit }
    copying { sub(/^        /, ""); print }
' .github/actions/stage-sdk/action.yml > "$workspace/producer-check.sh"
test -s "$workspace/producer-check.sh"
producers=$(jq -n '
    ["linux-x64","linux-arm64","macos-x64","macos-arm64","windows-x64","windows-arm64"] |
    to_entries | map({key: .value, value: {
        result: "success",
        outputs: {"archive-id": (.key + 1 | tostring), "archive-sha256": (.key | tostring * 64)}
    }}) | from_entries')
export SDK_MATRIX=full
PRODUCERS="$producers" bash -eu "$workspace/producer-check.sh"
report=workflows/release/assets/scripts/portability-report.sh
(
    export PRODUCERS="$producers" GITHUB_SHA=fixture GITHUB_RUN_ID=1
    bash "$report" docs/portability.md > "$workspace/report"
    test "$(grep -c '^| .* | `[a-f0-9]\{64\}` |$' "$workspace/report")" = 6
    for mutation in '/issues\/366)/s/Path/Due/' '/issues\/354)/d' '/issues\/358)/p' '/issues\/359)/s/ | [A-Za-z]* |$/ |/' '/issues\/360)/s/ | [A-Za-z]* |$/ | Pass |/'; do
        sed "$mutation" docs/portability.md > "$workspace/invalid.md"
        if cmp -s docs/portability.md "$workspace/invalid.md"; then
            echo "Portability fixture did not change the register" >&2
            exit 1
        fi
        reject bash "$report" "$workspace/invalid.md"
    done
)
for mutation in 'del(.["linux-arm64"])' '.["windows-x64"].result = "skipped"' \
    '.["macos-x64"].outputs["archive-id"] = "4"' '.["windows-arm64"].outputs["archive-sha256"] = "invalid"'; do
    invalid=$(jq "$mutation" <<< "$producers")
    reject env PRODUCERS="$invalid" bash -eu "$workspace/producer-check.sh"
done

(
    export SDK_MATRIX=dev GITHUB_SHA=fixture GITHUB_RUN_ID=1
    export PRODUCERS
    PRODUCERS=$(jq '.["macos-x64"] = {result:"skipped"}' <<< "$producers")
    bash -eu "$workspace/producer-check.sh"
    bash "$report" docs/portability.md > "$workspace/dev-report"
    test "$(grep -c '^| .* | `[a-f0-9]\{64\}` |$' "$workspace/dev-report")" = 5
    reject grep -F '| macos-x64 |' "$workspace/dev-report"
    reject env PRODUCERS="$producers" bash -eu "$workspace/producer-check.sh"
    reject env SDK_MATRIX=full bash -eu "$workspace/producer-check.sh"
    for mutation in 'del(.["windows-arm64"])' '.["macos-x64"].result = "cancelled"' \
        '.["linux-arm64"].outputs = .["linux-x64"].outputs' \
        '.["windows-arm64"].outputs["archive-sha256"] = .["windows-x64"].outputs["archive-sha256"]'; do
        invalid=$(jq "$mutation" <<< "$PRODUCERS")
        reject env PRODUCERS="$invalid" bash -eu "$workspace/producer-check.sh"
    done
)


bash workflows/check/assets/scripts/test-stack-ci.sh
bash workflows/check/assets/scripts/test-merged-pr-cancellation.sh
bash workflows/check/assets/scripts/test-native-reuse.sh
bash workflows/check/assets/scripts/test-stack-landing.sh
bash workflows/check/assets/scripts/test-native-matrix.sh "$workspace"

# LLDB must report the exact argument after the step. A caller value or a
# similarly prefixed argument cannot qualify a bad callee location.
sed -n '/^function(require_hosted_step /,/^endfunction()/p' \
    workflows/release/assets/scripts/installed-debugger.cmake > "$workspace/debug-step.cmake"
cat >> "$workspace/debug-step.cmake" <<'CMAKE'
set(frame "frame #0: NativeProof.HostedCallValues.Session.CheckInput at HostedCallValues.pipe")
set(log "${frame}:${entered}\n(long) scenario = 1\n(lldb) thread step-over\n")
string(APPEND log "${frame}:${stepped}\nreturn Result<int,Fault>.Failure\n(long) scenario = ${scenario}\n")
require_hosted_step("${log}")
CMAKE
cmake -Dentered=41 -Dstepped=42 -Dscenario=1 -P "$workspace/debug-step.cmake"
cmake -Dentered=42 -Dstepped=43 -Dscenario=1 -P "$workspace/debug-step.cmake"
reject cmake -Dentered=41 -Dstepped=42 -Dscenario=10 -P "$workspace/debug-step.cmake"
reject cmake -Dentered=41 -Dstepped=41 -Dscenario=1 -P "$workspace/debug-step.cmake"


# Synthetic archive contents exercise the inventory only. Native execution
# and binary architecture checks belong to the package and staging jobs.
bash workflows/release/assets/scripts/test-dev-sdk-inventory.sh "$workspace/inventory"

gate=workflows/release/assets/scripts/require-desktop-tls.sh
bash "$gate" dev true success skipped success success
bash "$gate" dev false skipped skipped skipped skipped
reject bash "$gate" dev true success success success success
reject bash "$gate" dev true skipped skipped success success
reject bash "$gate" dev true success skipped failure success
reject bash "$gate" dev true success skipped success cancelled
bash "$gate" full true success success success success
bash "$gate" full false skipped skipped skipped skipped
reject bash "$gate" full true success failure success success
reject bash "$gate" full true success success skipped success
reject bash "$gate" full true success success success cancelled

check_replay() {
    jq -n --arg name "$1" '{name:$name, expired:false, workflow_run:{id:7, head_repository_id:11}}' |
        bash workflows/tls.stream/assets/scripts/verify-replay-artifact.sh "$2" "${3:-7}" 11
}

check_replay native-sdk-macos-26-2 native-sdk-macos-26-
check_replay native-sdk-macos-26-performance-1 native-sdk-macos-26-
reject check_replay native-sdk-macos-26-performance-0 native-sdk-macos-26-
reject check_replay native-sdk-macos-26-performance-1 native-sdk-macos-26-intel-
reject check_replay native-sdk-macos-26-intel-performance-1 native-sdk-macos-26-intel-
reject check_replay native-sdk-macos-26-2 native-sdk-macos-26- 8

export GITHUB_OUTPUT="$workspace/output"
export GITHUB_STEP_SUMMARY="$workspace/summary"
export PIPELANG_NATIVE_TOOLCHAIN_PROOF="$workspace/sdk-proof"
export PIPELANG_CXX_RESOURCE_PROFILE=system
export DOCKPIPE_BIN=/usr/bin/true ImageOS=fixture ImageVersion=1
mkdir -p "$workspace/sdk-proof"/{sdk,build}
printf '%s\n' sdk > "$workspace/sdk-proof/sdk/manifest"

# Ignored inputs may exist locally. A forced addition at any depth must fail the check.
mkdir -p "$workspace/consumer/nested/.pipelang/local"
cp .gitignore "$workspace/consumer/"
(
    cd "$workspace/consumer"
    git init -q
    touch nested/pipelang.local.json nested/.pipelang/local/references.json
    git check-ignore -q nested/pipelang.local.json
    git check-ignore -q nested/.pipelang/local/references.json
    cmake -P "$local_inputs"
    git add -f nested/pipelang.local.json
    reject cmake -P "$local_inputs"
    grep -Fq nested/pipelang.local.json "$workspace/unexpected.log"
    git add -f nested/.pipelang/local/references.json
    reject cmake -P "$local_inputs"
    grep -Fq nested/.pipelang/local/references.json "$workspace/unexpected.log"
)

mkdir "$workspace/source"
cp .github/workflows/ci.yml "$workspace/ci.yml"
cd "$workspace/source"
git init -q
mkdir -p .github/workflows workflows/test/assets/scripts tests/json
workflow=.github/workflows/ci.yml
cp "$workspace/ci.yml" "$workflow"

# Capture the fixture tree without creating a commit.
snapshot() {
    git add -- .
    GITHUB_SHA=$(git write-tree)
    export GITHUB_SHA
}

snapshot
base=$GITHUB_SHA
sed -i -E 's@(github/codeql-action/upload-sarif.)[a-f0-9]{40}@\10000000000000000000000000000000000000000@' "$workflow"
snapshot
bash "$routing" "$base" "$GITHUB_SHA"
echo '# additional change' >> "$workflow"
snapshot
reject bash "$routing" "$base" "$GITHUB_SHA"

# Read the evidence fingerprint emitted by the fixture.
key() {
    : > "$GITHUB_OUTPUT"
    bash "$scripts/native-evidence.sh" fingerprint "$1" || return 1
    cut -d= -f2 "$GITHUB_OUTPUT"
}

flow=$(key compiler-flow)
core=$(key libraries-core)
json=$(key libraries-json)
normal=$(key json-normal)
[[ "$normal" != "$(key json-sanitizer)" ]]
echo model > tests/json/Entry.pipe
snapshot
[[ "$flow" == "$(key compiler-flow)" && "$core" == "$(key libraries-core)" ]]
[[ "$json" != "$(key libraries-json)" && "$normal" != "$(key json-normal)" ]]
echo flow > workflows/test/assets/scripts/native-tests-compiler-flow.sh
snapshot
[[ "$flow" != "$(key compiler-flow)" && "$core" == "$(key libraries-core)" ]]
echo changed > shared
snapshot
[[ "$core" != "$(key libraries-core)" ]]
echo stale >> shared
reject bash "$scripts/native-evidence.sh" fingerprint libraries-core
snapshot
core=$(key libraries-core)
echo sdk-change >> "$workspace/sdk-proof/sdk/manifest"
[[ "$core" != "$(key libraries-core)" ]]
echo 'Routing, change scope and SDK invalidation passed'

export GITHUB_REPOSITORY=Dockpipe-Industries/pipelang
export GITHUB_EVENT_NAME=pull_request GITHUB_BASE_REF=dev BASE_SHA="$base"
export TEST_KEY="$core"

# Serve workflow and artifact metadata from the local test fixture.
gh() {
    case "$2" in
        */actions/workflows/ci.yml/runs\?*)
            jq -n '{workflow_runs: [{head_sha: env.BASE_SHA, head_branch: "dev",
                head_repository: {full_name: env.GITHUB_REPOSITORY}, event: "push",
                path: ".github/workflows/ci.yml", conclusion: "success", id: 7, run_attempt: 2}]}'
            ;;
        */actions/runs/7/artifacts\?*)
            jq -n '{artifacts: [{expired: false, workflow_run: {id: 7}, id: 23,
                name: ("proof-2-" + env.TEST_KEY + "-" + env.TEST_KEY)}]}'
            ;;
        *) return 1 ;;
    esac
}
export -f gh
: > "$GITHUB_OUTPUT"
bash "$scripts/native-evidence.sh" lookup "$core"
grep -qx artifact=23 "$GITHUB_OUTPUT"
reject bash "$scripts/native-evidence.sh" lookup "$flow"
GITHUB_BASE_REF=staging reject bash "$scripts/native-evidence.sh" lookup "$core"
GITHUB_EVENT_NAME=push reject bash "$scripts/native-evidence.sh" lookup "$core"
echo 'Prior run provenance checks passed'

cd "$workspace"

# The ARM64 SQLite job must restore the precise bundle from its native
# producer. A stale digest must fail before any SDK file is extracted.
(
    bundle="$scripts/../../../build/assets/scripts/ci-sdk-bundle.sh"
    export RUNNER_TEMP="$workspace/bundle"
    export PIPELANG_CI_SDK_ARCHIVE="$RUNNER_TEMP/native-sdk.tar.gz"
    export PIPELANG_NATIVE_TOOLCHAIN_PROOF="$RUNNER_TEMP/restored"
    mkdir -p "$RUNNER_TEMP/source/sdk"
    printf 'producer input\n' > "$RUNNER_TEMP/source/sdk/fixture"
    tar -czf "$PIPELANG_CI_SDK_ARCHIVE" -C "$RUNNER_TEMP/source" sdk
    export PIPELANG_CI_SDK_SHA256
    PIPELANG_CI_SDK_SHA256=$(sha256sum < "$RUNNER_TEMP/source/sdk/fixture" | cut -d' ' -f1)
    reject sh "$bundle" restore
    grep -Fq 'Native SDK archive checksum differs' "$workspace/unexpected.log"
    test ! -e "$PIPELANG_NATIVE_TOOLCHAIN_PROOF"

    PIPELANG_CI_SDK_SHA256=$(sha256sum < "$PIPELANG_CI_SDK_ARCHIVE" | cut -d' ' -f1)
    sh "$bundle" restore
    cmp "$RUNNER_TEMP/source/sdk/fixture" "$PIPELANG_NATIVE_TOOLCHAIN_PROOF/sdk/fixture"
    test ! -e "$PIPELANG_CI_SDK_ARCHIVE"
)
echo 'Same-run SDK restore and mismatch refusal passed'

mkdir build restore
for root in build restore; do
    printf '%s\n' json_sample > "$root/json-contracts.txt"
    printf 'add_test(json_sample "%s/%s/json_sample")\n' "$workspace" "$root" > "$root/CTestTestfile.cmake"
done
cp /usr/bin/true build/json_sample
archive="$workspace/contracts.tar.gz"
checksum=$(bash "$scripts/json-binaries.sh" seal "$workspace/build" "$archive")
reject bash "$scripts/json-binaries.sh" restore "$workspace/restore" "$archive" "$flow"
echo json_missing >> restore/json-contracts.txt
reject bash "$scripts/json-binaries.sh" restore "$workspace/restore" "$archive" "$checksum"
cp build/json-contracts.txt restore/
bash "$scripts/json-binaries.sh" restore "$workspace/restore" "$archive" "$checksum"
cmp build/json_sample restore/json_sample
echo 'JSON inventory and checksum contracts passed'

# Evaluate the fixture timings against the toolchain build budget.
budget() {
    awk -v arch=x86_64 -v shard=toolchain-build -f "$scripts/native-budget.awk" "$1"
}
echo 'platform,shard,unit,mode,outcome,elapsed_seconds' > timings
for unit in build build-model-compiler sdk-tests; do
    echo "Linux-x86_64,toolchain-build,$unit,default,completed,100" >> timings
done
budget timings
sed s/100/700/g timings > slow
reject budget slow
head -3 timings > missing
reject budget missing
echo 'Timing budgets passed'

# An extra sanitizer execution cannot make up for one missing consumer.
injection_budget() {
    cmake -DPLATFORM=Windows-ARM64 -DSHARD=injection "-DREPORT=$1" -P "$scripts/fixture-budget.cmake"
}
{
    echo 'platform,shard,unit,mode,outcome,elapsed_seconds'
    for unit in sdk-verify-before sdk-verify-after; do
        echo "Windows-ARM64,injection,$unit,default,completed,1"
    done
    for consumer in di-integration di-concurrency di-shadow lifecycle-integration lifecycle-async lifecycle-hostile; do
        for mode in header compiled sanitizer; do
            echo "Windows-ARM64,injection,$consumer-$mode-run,$mode,completed,1"
        done
    done
} > injection.csv
injection_budget injection.csv
sed 's/lifecycle-hostile-sanitizer-run/unknown-sanitizer-run/' injection.csv > missing.csv
reject injection_budget missing.csv
sed 's/,completed,1$/,completed,120/' injection.csv > slow.csv
reject injection_budget slow.csv

fixture_budget() {
    cmake "-DPLATFORM=$1" -DSHARD=language "-DREPORT=$2" -P "$scripts/fixture-budget.cmake"
}
for platform in Linux-x86_64 Linux-aarch64 macOS-x86_64 macOS-arm64 Windows-X64 Windows-ARM64; do
    echo 'platform,shard,unit,mode,outcome,elapsed_seconds' > sample
    for unit in sdk-verify-before sdk-verify-after; do
        echo "$platform,language,$unit,default,completed,0.012" >> sample
    done
    for number in {1..10}; do
        echo "$platform,language,case-$number-sanitizer-run,sanitizer,completed,1.008" >> sample
    done
    fixture_budget "$platform" sample
    sed 's/1[.]008/75.1/g' sample > slow
    reject fixture_budget "$platform" slow
    head -n -1 sample > partial
    reject fixture_budget "$platform" partial
    sed 's/completed/failed/' sample > failed
    reject fixture_budget "$platform" failed
    cat sample sample > duplicate
    reject fixture_budget "$platform" duplicate
done

# A built target is not evidence of execution. Require both modes on every
# runner and the split Windows sanitizer processes in addition to the boundary.
json_receipts() {
    cmake "-DPLATFORM=$1" "-DPROOF=$workspace" "-DREPORT=$workspace/json.csv" \
        -P "$scripts/json-fixture-receipts.cmake"
}
for mode in normal sanitizer; do
    mkdir -p "$workspace/json-library/$mode"
    inventory="$workspace/json-library/$mode/json-contracts.txt"
    cp "$scripts/../../../../tests/json/portable-contracts.txt" "$inventory"
    while read -r contract; do
        echo "host,shard,json-library-$contract-$mode-run,$mode,completed,1" >> "$workspace/json.csv"
    done < "$inventory"
done
reject json_receipts Linux-x86_64
echo 'host,shard,json-library-large-array-run,default,completed,1' >> "$workspace/json.csv"
reject json_receipts macOS-arm64
profile="$workspace/json-library/normal/installed-profile.txt"
echo 'host,shard,json-profile-run,default,completed,1' >> "$workspace/json.csv"
for workload in native-small native-large native-boundary native-text typed-73 typed-131072 typed-1048576; do
    for attempt in 1 2 3 4 5; do
        echo "$workload-installed-$attempt parse_us=1 peak_rss_kib=10" >> "$profile"
    done
done
sed -i 's/native-text-installed-5/native-text-installed-4/' "$profile"
reject json_receipts macOS-arm64
sed -i '20s/native-text-installed-4/native-text-installed-5/' "$profile"
json_receipts macOS-arm64
reject json_receipts Windows-ARM64
for contract in json_native_contracts json_string_index_contracts; do
    echo "host,shard,json-library-$contract-aggregate-sanitizer-run,sanitizer,completed,1" >> "$workspace/json.csv"
done
json_receipts Windows-ARM64
sed -i 's/json_wire_source_contracts-normal-run,normal,completed/json_wire_source_contracts-normal-run,normal,failed/' "$workspace/json.csv"
reject json_receipts Linux-aarch64
