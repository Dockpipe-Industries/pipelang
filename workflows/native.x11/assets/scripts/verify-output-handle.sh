# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
for profile in debug release; do
    compile_lease "$assets/OutputHandle.pipe" OutputHandle output_handle "$profile" "$work/output-handle.o"
    compile_lease "$assets/StreamStart.pipe" StreamStart start_stream "$profile" "$work/stream-start.o"
    compile_lease "$assets/StreamFrame.pipe" StreamFrame frame_stream "$profile" "$work/stream-frame.o"
    "$cxx" -std=c++20 -pthread -Wall -Wextra -Werror -UNDEBUG -I"$sdk/include" \
        "$assets/TemporaryOutputHandleTest.cpp" "$work/output-handle.o" \
        "$work/stream-start.o" "$work/stream-frame.o" -o "$work/output-handle"
    env -i "$work/output-handle"
    printf 'Status-bearing output handle passed in %s.\n' "$profile"
done

reject_output_handle() {
    local name=$1 expected=$2 mutation=$3
    local stem="$work/handle-$name"
    sed "$mutation" "$assets/OutputHandle.pipe" > "$stem.pipe"
    if compile_lease "$stem.pipe" OutputHandle output_handle debug "$stem.o" > "$stem.log" 2>&1; then
        echo "Unexpected output handle admission for $name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_output_handle status 'owned handle requires an exact success status' 's/succeeds == Ready/succeeds == Text/'
reject_output_handle escape 'C argument type mismatch for Inspect' '/if (status != Ready)/i\        cint stale = Inspect(stream);'
reject_output_handle allocator 'resource context requires the default null value' 's/Disconnect(stream, null)/Disconnect(stream, stream)/'
reject_output_handle storage 'owned output slots must start null' 's/stream = null/stream = 0/'

reject_output_handle nonliteral 'requires one text literal' 's/SetString("proof")/SetString(null)/'
reject_output_handle mismatch 'matching ConstRef field' 's/options.version, version/options.mode, version/'
reject_output_handle self 'distinct local records' 's/options.version, version/options.version, options/'
reject_output_handle direct 'read-only pointer fields' '/options.names.SetStrings/a\        options.version = options.version;'
reject_output_handle protected 'unprotected local record' '/cint value = Inspect/i\            version.client.SetString("new");'

reject_output_handle count 'accessible only through SetStrings' '/options.names.SetStrings/a\        options.count = 1;'
reject_output_handle null 'requires non-null text literals' 's/"buffered"/null/'
reject_output_handle missing 'requires a preceding cuint count' 's/cuint count/cint count/'
reject_output_handle empty '1 to 4096 literals' 's/SetStrings(.*);/SetStrings();/'
reject_output_handle locked 'requires a local CStringList field' '/cint value = Inspect/i\            options.names.SetStrings("replacement");'

for profile in debug release; do
    compile_lease "$assets/Child.pipe" ChildLifetime child_lifetime "$profile" "$work/child.o"
    "$cxx" -std=c++20 -pthread -Wall -Wextra -Werror -UNDEBUG "$assets/TemporaryChildTest.cpp" \
        "$work/child.o" -o "$work/child"
    env -i "$work/child"
    printf 'Child handle lifetime passed in %s.\n' "$profile"
done

reject_child() {
    local stem="$work/child-$1" expected=$2 mutation=$3
    sed "$mutation" "$assets/Child.pipe" > "$stem.pipe"
    if compile_lease "$stem.pipe" ChildLifetime child_lifetime debug "$stem.o" > "$stem.log" 2>&1; then
        echo "Unexpected child handle admission for $1" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_child borrowed 'standalone handle without a borrowed parent' \
    's/Run(Ptr<Parent> parent/Run(LeaseStart<Create> lease, Ptr<Parent> parent/'
reject_child parent 'finally must release the acquired handle' 's/Destroy(parent, child/Destroy(source, child/'
reject_child wrong 'matching opaque pointer field' 's/request.source, source/request.source, mode/'
reject_child field 'field must belong' 's/request.source, source/request.mode, source/'

compile_direct_pair() {
    "$compiler" --source "$1" --entry "NativeProof.Operation.$2.Run" --target linux-x64 \
        --c-interop-cxx "$cxx" --c-interop-symbol "direct_$2" --c-interop-include "$sdk/include" \
        --c-interop-include "$assets/operation" --profile "$profile" --output "$3"
}

for profile in debug release; do
    for entry in PairStart PairView PairStop; do
        compile_direct_pair "$assets/operation/$entry.pipe" "$entry" "$work/$entry.o"
    done
    "$cxx" -std=c++20 -pthread -Wall -Wextra -Werror -UNDEBUG -I"$sdk/include" \
        "$assets/operation/TemporaryPairViewTest.cpp" "$assets/operation/TemporaryPair.cpp" \
        "$work/PairStart.o" "$work/PairView.o" "$work/PairStop.o" -o "$work/direct-pair"
    env -i "$work/direct-pair"
    printf 'Direct paired binding and rollback passed in %s.\n' "$profile"
done

sed 's/addressOf(count), null/addressOf(count), lease.Owner/' "$assets/StreamFrame.pipe" > "$work/bad-peers.pipe"
if compile_lease "$work/bad-peers.pipe" StreamFrame peers debug "$work/bad-peers.o" > "$work/bad-peers.log" 2>&1; then
    echo "A borrowed handle cannot substitute for writable handle array storage" >&2
    exit 1
fi
grep -F 'optional handle array requires null or a matching handle table' "$work/bad-peers.log"
test ! -e "$work/bad-peers.o"

for profile in debug release; do
    compile_lease "$assets/EndpointStart.pipe" EndpointStart endpoint_start "$profile" "$work/endpoint-start.o"
    compile_lease "$assets/ViewSource.pipe" ViewSource view_source "$profile" "$work/view-source.o"
    compile_lease "$assets/ViewStart.pipe" ViewStart view_start "$profile" "$work/view-start.o"
    compile_lease "$assets/PairedHandleStart.pipe" PairedHandleStart start_pair "$profile" "$work/start-pair.o"
    compile_lease "$assets/PairedHandleFrame.pipe" PairedHandleFrame use_pair "$profile" "$work/use-pair.o"
    "$cxx" -std=c++20 -pthread -Wall -Wextra -Werror -UNDEBUG -I"$sdk/include" \
        "$assets/TemporaryPairedHandleTest.cpp" "$work/start-pair.o" "$work/use-pair.o" \
        "$work/view-source.o" "$work/view-start.o" "$work/endpoint-start.o" -o "$work/output-pair"
    env -i "$work/output-pair"
    printf 'Owned output pair survived 4096 frames and closed child first in %s.\n' "$profile"
done

reject_pair() {
    local name=$1 expected=$2 mutation=$3
    local stem="$work/pair-$name"
    sed "$mutation" "$assets/PairedHandleStart.pipe" > "$stem.pipe"
    if compile_lease "$stem.pipe" PairedHandleStart start_pair debug "$stem.o" > "$stem.log" 2>&1; then
        echo "Unexpected owned pair admission for $name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_pair lexical 'matching child acquisition' 's/using lease (lease, status = Create/using (status = Create/'
reject_pair displaced 'must use the parent acquired by this lease' \
    's/lease, cint mode)/lease, Ptr<Parent> foreign, cint mode)/;s/status = Create(parent,/status = Create(foreign,/'

reject_pair position 'a lease view must follow' 's/lease, cint mode)/lease, cint mode, LeaseView<Create> view)/'
reject_pair owner 'a lease view requires a parent-owned' 's/lease, cint mode)/lease, LeaseView<Create> view, cint mode)/'

reject_endpoint() {
    local name=$1 expected=$2 mutation=$3
    local stem="$work/endpoint-$name"
    sed "$mutation" "$assets/EndpointStart.pipe" > "$stem.pipe"
    if compile_lease "$stem.pipe" EndpointStart endpoint_start debug "$stem.o" > "$stem.log" 2>&1; then
        echo "Unexpected independent handle admission for $name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_endpoint raw 'independent output requires an enumerated handle' \
    's/source, cint mode)/source, Ptr<Endpoint> raw, cint mode)/;s/endpoints.At(1)/raw/'
reject_endpoint borrowed 'independent output requires an enumerated handle' 's/endpoints.At(1)/source.Owner/'
reject_endpoint view 'enumerated start must borrow a paired handle lease' 's/LeaseView<Create>/LeaseView<ConnectEndpoint>/'
reject_endpoint retire 'endLease requires a live frame lease' '/cint inspected/i\        endLease(source);'
