# Publishing a snapshot to existing value storage

The optional `publication` section of a `pipelang.cpp-snapshot.v1` descriptor
maps successful record payloads into thread-bound C++ value owners. See the
Weather example in `workflows/native.x11/assets/snapshot/Station.json`.

Select one or more exported method names in `methods`. For each owner, supply
the header and qualified class, its thread identifier member, a source
record field and a destination record member. The declared C++ types grant
the generated `Publication` class access to private fields where appropriate.
The compiler maps nested scalar source paths to direct members. Two uint32
fields can target the low and high halves of one uint64. Signed int fields
preserve all 64 bits. A uint32 narrowing must fit its destination.

Each sparse array mapping names a list of records, integer index and value
fields and a fixed array member. Missing entries are zero. Duplicate entries
must agree. The projection stages the records, arrays and assignment bitsets
under a combined 16 KiB guard. A wrong owner thread, invalid index, conflicting
value or narrowing failure leaves every owner unchanged.

Call `Publication::publish_Read(report, sensor)` for the example's Read
operation. Check the returned InvocationResult before using the new values.
The method does no I/O and never invokes the source receiver. Only publish
data obtained from the matching checked receiver.

An operation may consume input before reporting a fault or cancellation.
Use an optional delivery mapping to publish exactly the state the receiver
reports as applied. For example, add this member inside publication.

```json
"delivery": {
    "Delta": { "field": "applied", "publisher": "Read" }
}
```

Both methods must be selected for publication. Delta takes a cancellation
token and its error record must carry an optional Read payload. The generated
Publication::call_Delta checks all owner threads before dispatching once.
Success publishes the Delta data. Failure and cancellation publish only a
present applied value. Read supplies the projection and is never called.
Check both the publication status and the original response. A refused
dispatch has no response. A conversion error leaves the owners unchanged
and preserves the response, including any original diagnostic.

## Owned native collections

A selected operation can also convert one ordered list of records into
native values. For the Weather example, this publication member maps an
observation to a Sample constructed from a Data value and an owned label.

```json
"collections": {
    "Read": {
        "header": "TemporarySample.h",
        "type": "Sample",
        "rows": "readings",
        "limit": 1024,
        "arguments": [
            {
                "type": "Sample::Data",
                "members": { "index": "position.index", "quality": "quality" }
            },
            "label"
        ]
    }
}
```

Call Publication::collect_Read(report, destination) with a vector of Sample.
The conversion checks the declared bound (1 through 4096), builds an ordered
temporary vector and swaps only after every row succeeds. It neither invokes
the receiver nor publishes owner state. Passing a successful empty result
clears the destination. Check the returned InvocationResult independently
of the receiver and owner publication outcomes.

A direct argument names a string or boolean field. A structured argument
initializes a native type and assigns the selected fields. Specify record
to select a nested source record. Native member paths admit identifiers
separated by dots. Enums match by member name. Integers must fit the native
storage or the underlying integer type of a native enum. Source code owns
the valid domain for numeric enum codes. A bits array may name int fields
whose exact representation is required in unsigned 64-bit storage. Other
scalars require matching types. Native constructors own their arguments
and must preserve the lifetime of copied observations.

### Typed collection outcomes

A delivery can follow a dotted field path through error records to the
optional consumed prefix. The final field must match the publisher's input.
An optional `result` mapping on that delivery generates an `invoke_` entry
point for a collection method. It accepts a native stop token, checks owner
threads before dispatch, and calls the source method once. The source
diagnostic supplies a string message and an optional enum code. Enum members
map by name to the native error type. Cancellation preserves the message.
The configured thread error handles refused admission. The configured
invalid error covers missing codes and projection failures. Callers needing
the full source fault and publication status can still use `call_` directly.

A status operation returning `Result<void, E>` can also participate in
delivery. It requires a delivery binding and a record publisher for any
consumed prefix on failure or cancellation. Success leaves owner storage
unchanged and the typed invoker calls `Success({})`. No collection is needed.
