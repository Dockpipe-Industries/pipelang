#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compile only. The child executable is a deliberately absent fixture.
set -euo pipefail
compiler=${1:?Supply pipelang-objectc}
llc=${2:?Supply llc}
sdk=${3:?Supply the process source SDK}
manifest=${4:?Supply its manifest}
pin=${5:?Supply the pinned SDK manifest digest}
proof=${6:?Supply a new absolute result directory}
target=${7:-linux-x64}
extension=o
if [[ $target == windows-* ]]; then
    extension=obj
fi
object="$proof/session.$extension"
mkdir "$proof"
cd "$proof"
mkdir -p app/src Bridge/src Storage/src
digest() {
    sha256sum < "$1" | cut -d ' ' -f1
}
test "$(digest "$manifest")" = "$pin"
cat > app/src/Session.pipe <<'PIPE'
module ServiceProbe;
import Bridge;

public Class Session {
    public static Result<int,string> Run(CancellationToken token) {
        return Proxy.Read<int>(42, token);
    }
}
PIPE
cat > Bridge/src/Bridge.pipe <<'PIPE'
module Bridge;
import Storage;

public Class Proxy {
    public static Result<int,string> Read<T>(T value, CancellationToken token) {
        return Reader.Load(token);
    }
}
PIPE
reference() {
    local name=$1
    jq -n --arg name "$name" --arg hash "$(digest "$name/src/$name.pipe")" '{
        protocol: "pipelang.source-library.v1", name: $name, version: "1.0.0", source_root: "src",
        sources: [{path: ($name + ".pipe"), sha256: $hash}]
    }' > "$name/library.json"
    jq -n --arg root "$proof/$name" --arg hash "$(digest "$name/library.json")" '{
        root: $root, descriptor: "library.json", sha256: $hash
    }'
}
write_project() {
    local declaration=$1
    cat > Storage/src/Storage.pipe <<PIPE
module Storage;
import PipeLang.Processes;

public Class Reader {
    public static Result<int,string> Load(CancellationToken token) {
        var result = Process.$operation($arguments$declaration);
        return Result<int,string>.Success(result.$field);
    }
}
PIPE
    jq -n --argjson bridge "$(reference Bridge)" --argjson storage "$(reference Storage)" --arg pin "$pin" '{
        protocol: "pipelang.source-library-references.v1",
        libraries: [$bridge, $storage, {sdk_library: "PipeLang.Processes", sdk_manifest_sha256: $pin}]
    }' > libraries.json
}
references="$proof/libraries.json"
compile() {
    timeout 30 "$compiler" --project-root "$proof/app" --project-entry Session.pipe --source-root src \
        --entry ServiceProbe.Session.Run --runtime --target "$target" \
        --sdk-prefix "$sdk" --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin" \
        --source-libraries "$references" --llc "$llc" \
        --output "$object" "$@"
}
reject() {
    local label=$1 message=$2 status=0
    shift 2
    compile "$@" > "$label.out" 2> "$label.log" || status=$?
    test "$status" = 1
    test ! -s "$label.out"
    grep -F -- "$message" "$label.log"
    cmp "$object" prior.o
}
chain='ServiceProbe.Session.Run -> Bridge.Proxy.Read<int> -> Storage.Reader.Load'
for operation in Run Start; do
    if [[ $operation == Run ]]; then
        arguments='"/fixture/tool", [], "/fixture", 500, 64, 64, token'
        field=exitCode
    else
        arguments='"/fixture/tool", [], "/fixture", [], 64, token'
        field=handle
    fi

    write_project ''
    compile --target-capabilities process
    cp "$object" prior.o
    write_project ', ["network", "filesystem"]'
    compile --target-capabilities network,process,filesystem --print-package-effects > "$operation.json"
    cmp "$object" prior.o
    jq -e '
        .protocol == "pipelang.package-effects.v2" and
        (.operations | map(.method) | sort) == ["Bridge.Proxy.Read<int>", "Storage.Reader.Load"] and
        all(.operations[]; .requires == ["filesystem", "network", "process"]) and
        [.sdk_imports[].sdk_library] == ["PipeLang.Processes"]
    ' "$operation.json" > /dev/null
    compile --target-capabilities network,process,filesystem --require-package-effects-coverage \
        --package-effects "$proof/$operation.json" --package-effects-sha256 "$(digest "$operation.json")"
    cmp "$object" prior.o
    reject "$operation-network" "target $target lacks capability network required by $chain" --target-capabilities filesystem,process
    reject "$operation-process" "target $target lacks capability process required by $chain" --target-capabilities filesystem,network
    reject "$operation-filesystem" "target $target lacks capability filesystem required by $chain" --target-capabilities process,network
    cp "$object" "$operation.$extension"
    if [[ $target == linux-rv64gc-hosted ]]; then
        reject "$operation-default" "target $target lacks capability process required by $chain"
    fi
    jq '.operations[0].requires -= ["network"]' "$operation.json" > omitted.json
    reject "$operation-omitted" "omits required capability network" \
        --target-capabilities network,process,filesystem \
        --package-effects "$proof/omitted.json" --package-effects-sha256 "$(digest omitted.json)"
    write_project ', []'
    reject "$operation-empty" 'nonempty array literal'
    write_project ', ["network", "network"]'
    reject "$operation-duplicate" 'duplicate child capability network'
    write_project ', ["unsupported"]'
    reject "$operation-unknown" 'unknown child capability unsupported'
    write_project ', ["net" + "work"]'
    reject "$operation-expression" 'child capability must be a string literal'
    write_project ', "network"'
    reject "$operation-scalar" 'nonempty array literal'
done
