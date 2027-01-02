# Direct native values

This local compiler candidate addresses a gap in the direct C interop profile.
An application with a host-owned document or text field previously needed
individual native imports to read, edit and traverse it. A synchronous entry
can now receive native values directly. The feature is limited to the C++
emission path and uses the target toolchain's standard library ABI. It does
not change the ordinary model or the PipeLang.Json codec API.

| Parameter | Caller storage | Operations |
| --- | --- | --- |
| `string` | `const std::string*` | ByteLength, ByteAt |
| `Ref<string>` | `std::string*` | ByteLength, ByteAt, Truncate, Append |
| `List<cint>` | `const std::vector<int>*` | Count, At |
| `JsonDocument` | `pipelang::native::JsonDocument*` | Indexed JSON reads, construction and mutation |

Keep all values alive on the calling thread until the entry returns. Supply
distinct, aligned storage. Strings support 1 MiB and integer lists support
4,096 elements. ByteAt returns an unsigned byte. A byte offset may fall
inside a UTF-8 sequence, so callers choose scalar boundaries. Append takes
a borrowed string. Ref edits publish only after a zero result. The direct
entry returns -1 on the wrong thread, -2 for invalid storage, range or
allocation, and -3 on exhaustion of the existing step budget.

## Document lifetime

Include the installed native_document.hpp and provide the same nlohmann
JSON headers and ABI settings to the caller and generated units. The
repository supplies these headers under src/native/third_party. A document
indexes up to 1,048,576 slots including the missing value at zero. Integer
indices are local to their originating document. The caller must bound
input size and nesting and discard failed requests before publishing.
Mutations are immediate within a document. The slot cap is not a byte cap.
Use NullPolicy::AsMissing only when explicit null and absence are equivalent.

Field and SetField take literal keys. Get and Assign take string indices.
Literal, Number, Object, Array and Clone store new values. Count returns
-1 for a non-array. Size accepts strings and collections. Item requires
an in-range position. ItemOrMissing and FieldItem return zero for an absent
row. Find returns -1 when a member is missing. Append adds a stored value,
Push adds literal text and Replace updates an existing position or appends
at -1. RemoveAt rejects invalid positions. Integer reads a nonnegative cint.
ByteLength rejects non-text and embedded NUL. Use the generated native
entry only with trusted source and a matching compiler and runtime.

## Document text operations

The direct profile can scan byte strings with FindAny and ByteAt. FindAny
starts at the supplied offset, includes that position and returns -1 when
no byte from the literal set occurs. ByteAt returns an unsigned byte.
Slice and AppendRange take a half-open byte range. Choose UTF-8 boundaries
in the calling code. AppendText accepts a literal. AppendRange reads from
a distinct source index. The maximum slice, append result and Parse input
size is 1 MiB. A bad range, aliased append or oversized result fails the
entry. Parse decodes JSON and returns zero for malformed or non-text input.
The document's null policy applies to a successfully parsed JSON null.

## Isolated Linux x64 reproduction

From a source archive set BUILD to the configured model build, SDK to
the relocated SDK with the candidate compiler and header, and OUT to
a fresh scratch directory.

```sh
cmake --build "$BUILD" --target pipelang-sdk-tool-tests -j2
"$BUILD/sdk-tools/pipelang-sdk-tool-tests" --native-value-contracts
"$SDK/share/pipelang-model/native-application/pipelang-objectc" \
    --source tests/native-values/Probe.pipe --entry Test.NativeValues.Probe.Run \
    --target linux-x64 --c-interop-emit-cxx --c-interop-symbol probe_values \
    --profile release --output "$OUT/generated.cpp"
c++ -std=c++20 -DPIPELANG_C_INTEROP_ULONG_OWNER -I"$SDK/include" \
    -Isrc/native/third_party "$OUT/generated.cpp" tests/native-values/Probe.cpp -o "$OUT/probe"
"$OUT/probe"
```

The probe is a direct interop entry, independent of the selectable model
fixture inventory. Full six-target compiler acceptance remains open.
