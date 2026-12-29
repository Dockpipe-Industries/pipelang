#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
sdk_digest=$2
link_sdk=$3
link_digest=$4
llc=$5
proof=$6
gdb=$7
assets=$(cd "$(dirname "$0")/.." && pwd -P)
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
sdk_tool="$sdk/bin/pipelang-sdk-tool"

mkdir "$proof" "$proof/src"
cp "$assets/standalone-json/OwnedCodec.pipe" "$proof/src/"
"$sdk_tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$sdk_digest"
"$sdk_tool" verify --prefix "$link_sdk" --manifest "$link_sdk/link-sdk.json" --sha256 "$link_digest"
jq -n --arg pin "$sdk_digest" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Json", sdk_manifest_sha256: $pin}]
}' > "$proof/references.json"

build() {
    local entry_module="${2:-BrowserCodecExample}"
    "$sdk/bin/pipelang" build --target linux-x64 --profile release \
        --project-root "$proof" --project-entry "$1.pipe" \
        --entry "$entry_module.$1.Run" \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$sdk_digest" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" \
        --llc "$llc" --linker /usr/bin/ld --output "$proof/$1"
}

# A second record in this module exercises shared scalar and field handling.
cp "$assets/standalone-json/SharedCodec.pipe" "$proof/src/"
build SharedCodec
output=$(timeout --kill-after=1s 10s "$proof/SharedCodec")
test "$output" = 42

build OwnedCodec
output=$(timeout --kill-after=1s 10s "$proof/OwnedCodec" 0)
test "$output" = 42

# Stop at parse entry after the codec has opened the document and appended its
# bytes. Non-stop mode lets the launcher's cancellation watcher run at the stop.
mkfifo "$proof/cancel.fifo"
cat > "$proof/cancel.gdb" <<'GDB'
set non-stop on
set disable-randomization off
break pipelang::json::Reader::complete
commands
    silent
    disable 1
    printf "Signalling cancellation after JSON document acquisition\n"
    shell printf x >&3
    shell sleep 0.05
    continue
end
run
GDB
timeout --kill-after=1s 10s "$gdb" -nx -batch --return-child-result \
    -x "$proof/cancel.gdb" --args "$proof/OwnedCodec" 1 --cancel-body-on-readable-fd=3 \
    3<>"$proof/cancel.fifo" > "$proof/cancel.log" 2>&1
grep -Fx 'Signalling cancellation after JSON document acquisition' "$proof/cancel.log"
grep -Fx 42 "$proof/cancel.log"

cat > "$proof/src/NamedVarCodec.pipe" <<'PIPE'
module NamedVarExample;

import PipeLang.Json;

public Record var {}

public json(identity) Record SecondMarker {
    public string Label;
}

public json(identity) Record Marker {
    public int Value;
}

public Class NamedVarCodec {
    public static Result<int,string> Run() {
        ByteBuffer bytes = try MarkerJsonCodec.EncodeOwned(new Marker { Value = 42 },
            64, false, CancellationToken.None);
        Marker decoded = try MarkerJsonCodec.DecodeOwned(bytes,
            new JsonReadLimits { inputBytes = 64 }, true, CancellationToken.None);
        return Result<int,string>.Success(decoded.Value);
    }
}
PIPE
build NamedVarCodec NamedVarExample
output=$(timeout --kill-after=1s 10s "$proof/NamedVarCodec")
test "$output" = 42

cat > "$proof/src/BorrowedCodec.pipe" <<'PIPE'
module BrowserCodecExample;

import PipeLang.Json;

public json(snake_case) Record BorrowedSession {
    public List<JsonNode> Parts;
}

public Class BorrowedCodec {
    public static int Run() {
        var result = BorrowedSessionJsonCodec.DecodeOwned(ByteBuffer.FromUtf8("{}"),
            new JsonReadLimits {}, true, CancellationToken.None);
        return 42;
    }
}
PIPE
if build BorrowedCodec > "$proof/borrowed.log" 2>&1; then
    printf 'The installed compiler admitted owned decode of borrowed JSON nodes.\n' >&2
    exit 1
fi
grep -F "no exact matching method overload for 'DecodeOwned'" "$proof/borrowed.log"
test ! -e "$proof/BorrowedCodec"

sha256sum "$manifest" "$link_sdk/link-sdk.json" "$proof/OwnedCodec" "$proof/SharedCodec" "$proof/NamedVarCodec" > "$proof/inputs.sha256"
printf 'Installed one-shot JSON codec contracts passed\n'
