#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compile-only capability checks for the v19 SDK. No child is launched.
set -euo pipefail
compiler=$1
llc=$2
sdk=$3
manifest=$4
digest=$5
proof=$6
test "$(sha256sum < "$manifest" | cut -d ' ' -f1)" = "$digest"
mkdir "$proof"
cd "$proof"
mkdir src
jq -n --arg digest "$digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Processes", sdk_manifest_sha256: $digest}]
}' > references.json

compile() {
    timeout 20 "$compiler" --target linux-x64 --runtime --entry ServiceProof.App.Run \
        --project-root "$PWD" --source-root src --project-entry Entry.pipe \
        --source-libraries "$PWD/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$digest" \
        --llc "$llc" --output "$PWD/$operation.o" "$@"
}

for operation in Run Start ReadReady Stop; do
    case "$operation" in
        Run)
            call='Process.Run("/fixture/tool", [], "/fixture", 500, 64, 64, token)'
            field=exitCode
            ;;
        Start)
            call='Process.Start("/fixture/tool", [], "/fixture", [], 64, token)'
            field=handle
            ;;
        ReadReady)
            call='Process.ReadReady(1, 64, 500, token)'
            field=line.Length
            ;;
        Stop)
            call='Process.Stop(1, 100, 500)'
            field=exitCode
            ;;
    esac
    cat > src/Entry.pipe <<PIPE
module ServiceProof;
import PipeLang.Processes;

public Class App {
    private static int Invoke(CancellationToken token) {
        var result = $call;
        return result.$field;
    }

    public static Result<int,string> Run(CancellationToken token) {
        return Result<int,string>.Success(Invoke(token));
    }
}
PIPE
    compile --target-capabilities process
    test -s "$operation.o"
    cp "$operation.o" "$operation.accepted"
    if compile --target-capabilities filesystem,network > "$operation.log" 2>&1; then
        echo "Process.$operation admitted without process capability" >&2
        exit 1
    fi
    grep -F 'Entry.pipe:6: target linux-x64 lacks capability process required by ServiceProof.App.Run -> ServiceProof.App.Invoke' \
        "$operation.log"
    cmp "$operation.accepted" "$operation.o"
done
