#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
assets=$(cd "$(dirname "$0")/.." && pwd -P)
sdk=${1:?Supply the installed SDK}
pin=${2:?Supply its manifest digest}
kit=${3:?Supply an ELF link SDK}
kitPin=${4:?Supply the link SDK digest}
target=${5:?Supply the target selector}
proof=${6:?Supply a fresh absolute output directory}
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
llc=$(command -v llc)
digest() {
    sha256sum < "$1" | cut -d' ' -f1
}
verify() {
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$sdk" --manifest "$sdk/share/pipelang-model/sdk-manifest.json" --sha256 "$pin"
    "$sdk/bin/pipelang-sdk-tool" verify --prefix "$kit" --manifest "$kit/link-sdk.json" --sha256 "$kitPin"
}
verify
mkdir "$proof"
cd "$proof"
bash "$assets/scripts/stage-checked-consumer.sh" "$sdk" "$proof/input"
project="$proof/input/publisher"
cp "$assets/MonitorApp.pipe" "$project/src/"
"$compiler" --describe-target --target "$target" --link-sdk-sha256 "$kitPin" --target-capabilities filesystem > filesystem.json
description=$(digest filesystem.json)

# Exercise both sides of the backend boundary. Never execute the controlled objects.
cat > emission <<'BACKEND'
#!/usr/bin/env bash
set -euo pipefail
llc "$@" > "$CASE/input.o"
llvm-objcopy --redefine-sym "pipelang_native_v19_file_write_atomic=$SYMBOL" "$CASE/input.o" "$CASE/fixture.o"
llvm-nm --undefined-only --just-symbol-name "$CASE/fixture.o" > "$CASE/imports"
grep -Fxq "$SYMBOL" "$CASE/imports"
cat "$CASE/fixture.o"
BACKEND
cat > linker <<'LINKER'
#!/usr/bin/env bash
set -euo pipefail
ld.lld "$@"
case "$VARIANT" in
    stripped) llvm-strip --strip-all app ;;
    missing) llvm-objcopy --strip-symbol=pipelang_native_v19_file_write_atomic app ;;
esac
LINKER
chmod +x emission linker
compile() {
    local backend=$1
    shift
    "$compiler" --project-root "$project" --project-entry MonitorApp.pipe \
        --entry MonitorConsumer.Entry.Qualify --source-libraries "$project/.pipelang/references.json" \
        --target "$target" --target-description "$proof/filesystem.json" --target-description-sha256 "$description" \
        --executable --link-sdk "$kit" --link-sdk-sha256 "$kitPin" --linker "$proof/linker" \
        --profile "$profile" --llc "$backend" --output "$PWD/service" --require-package-effects-coverage "$@"
}
for profile in debug release; do
    mkdir "$proof/$profile"
    cd "$proof/$profile"
    export VARIANT=clean
    compile "$llc" --print-package-target-lock > reference.lock
    cp service preserved
    lock=(--package-target-lock "$PWD/reference.lock" --package-target-lock-sha256 "$(digest reference.lock)")
    compile "$llc" "${lock[@]}"
    cmp service preserved
    for variant in stripped missing process tcp allocator read native; do
        mkdir "$variant"
        export CASE=$PWD/$variant
        export VARIANT=$variant
        backend=$proof/emission
        case "$variant" in
            stripped|missing) backend=$llc ;;
            process) export SYMBOL=pipelang_native_v19_process_run ;;
            tcp) export SYMBOL=pipelang_native_v19_tcp ;;
            allocator) export SYMBOL=malloc ;;
            read) export SYMBOL=pipelang_native_v19_file_read ;;
            native) export SYMBOL=pipelang_dependency_v1_fixture ;;
        esac
        status=0
        compile "$backend" "${lock[@]}" > "$CASE/stdout" 2> "$CASE/log" || status=$?
        test "$status" = 1
        test ! -s "$CASE/stdout"
        cmp service preserved
        case "$variant" in
            stripped) reason='native dependency signature verification requires linked ELF symbols' ;;
            missing) reason='missing linked package runtime function: pipelang_native_v19_file_write_atomic' ;;
            *) reason="target $target package object has undeclared external symbol: $SYMBOL" ;;
        esac
        grep -Fxq "pipelang-objectc: $reason" "$CASE/log"
        echo "$target $profile $variant refused"
    done
done
verify
