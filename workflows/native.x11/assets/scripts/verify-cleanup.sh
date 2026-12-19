# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run inside the operation fixture with the same verified provider archive.
reject_cleanup() {
    local name=$1 expected=$2
    # Hosted validation uses an ordinary receiver. Keep the executable
    # entry static for the standalone positive proof.
    sed -i 's/public static int Run()/public StatusProof() {}\n\n    public int Run()/' "$cleanup_source"
    if "$compiler" --project-root "$work/cleanup" --project-entry StatusProof.pipe \
        --entry OperationProof.StatusProof.Run --host-symbol cleanup_status \
        --target linux-x64 --llc "$llc" --linker /usr/bin/ld \
        --source-libraries "$work/libraries.json" --native-dependencies "$work/cleanup.json" \
        --native-dependencies-sha256 "$(digest "$work/cleanup.json")" \
        --output "$work/$name.o" > "$work/$name.log" 2>&1; then
        printf 'Unexpected cleanup admission for %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$work/$name.log"
    test ! -e "$work/$name.o"
}

mkdir -p "$work/cleanup/src"
cleanup_source="$work/cleanup/src/StatusProof.pipe"
cp "$assets/StatusProof.pipe" "$cleanup_source"
/usr/bin/jq 'del(.cleanup_operations)' "$work/native.json" > "$work/cleanup.json"
reject_cleanup undeclared-cleanup 'native operation is not declared for cleanup:'
/usr/bin/jq '.cleanup_operations += ["status_stop"]' "$work/native.json" > "$work/cleanup.json"
reject_cleanup duplicate-cleanup 'undeclared or duplicate cleanup native operation'
/usr/bin/jq '.nonblocking_operations = ["status_stop"]' "$work/native.json" > "$work/cleanup.json"
reject_cleanup conflicting-cleanup 'conflicting native operation classifications'
cp "$work/native.json" "$work/cleanup.json"
sed 's/CallCleanup("status_stop", packet, 0/CallCleanup("status_stop", packet, 1/' \
    "$assets/StatusProof.pipe" > "$cleanup_source"
reject_cleanup output-cleanup 'Native.CallCleanup requires zero or four status bytes'
sed 's/Native.CallCleanup/Native.Call/g' "$assets/StatusProof.pipe" > "$cleanup_source"
reject_cleanup blocking-cleanup 'blocking Native.Call is forbidden in async, lock and finally call closures'
sed 's/            Retire(packet);/            var gate = Lock.Create(); lock (gate) { Retire(packet); }/' \
    "$assets/StatusProof.pipe" > "$cleanup_source"
reject_cleanup lock-cleanup 'Native.CallCleanup is forbidden in async and lock call closures'
sed '$d' "$assets/StatusProof.pipe" > "$cleanup_source"
cat >> "$cleanup_source" <<'PIPE'
    public async Task<Result<int,string>> Suspended(NativePacket packet) {
        Retire(packet);
        return Result<int,string>.Success(0);
    }
}
PIPE
reject_cleanup async-cleanup 'Native.CallCleanup is forbidden in async and lock call closures'
sed 's/void Retire(NativePacket packet)/void Retire(NativePacket packet, CancellationToken token)/;s/Retire(packet);/Retire(packet, CancellationToken.None);/;s/result = Native.CallCleanup("status_stop", packet, 0, CancellationToken.None)/result = Native.CallCleanup("status_stop", packet, 0, token)/' \
    "$assets/StatusProof.pipe" > "$cleanup_source"
reject_cleanup token-cleanup 'Native.CallCleanup requires zero or four status bytes and CancellationToken.None'
