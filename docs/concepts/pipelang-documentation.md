# Checked source documentation

PipeLang project documentation uses XML fragments in full-line comments beginning
with exactly three slashes. Consecutive comment lines form a block. Place the
block directly above the declaration's first token, including its access or
declaration modifiers. A blank line, an ordinary comment, or intervening code
breaks attachment. Comments inside a method body and detached blocks are ordinary
trivia. The documentation pass attaches blocks to classes, records, interfaces,
enums, their fields, constants, methods, constructors and enum values.

```pipe
module Example;

/// <summary>Calculates prices.</summary>
public Class Price {
    /// <summary>Doubles a quantity. Compare <see cref="Twice(int)"/>.</summary>
    /// <param name="quantity">Quantity to repeat.</param>
    /// <returns>The doubled quantity.</returns>
    public pure int Twice(int quantity) => quantity + quantity;
}
```

The allowed top-level elements are one each of `summary`, `remarks`, `example` and
`returns`, and one `param` or `typeparam` per declared name.
`returns` applies to methods with a value return. Element names and attributes
are case-sensitive. Section bodies accept text and inline `<see cref="…"/>`
elements. Quote attribute values. The parser accepts UTF-8, the five predefined
XML entities and numeric character references. XML declarations, document type
declarations, processing instructions, CDATA, additional elements and custom
entities are rejected. The parser reads only the comment text.

After removing the indentation, slash prefix and one optional following space
from each line, the compiler joins lines with LF. It trims leading and trailing
XML whitespace from each section. The plain text includes the spelling of
inline references, and the graph carries the corresponding edges separately.

A reference can name a member of the enclosing type, an accessible inherited
member, a directly imported type or its member, or a fully qualified name
visible from the comment's fragment.
A callable reference can include a parenthesized list of PipeLang parameter
types to distinguish overloads. Use an explicit type parameter list to name
a generic declaration. Escape angle brackets in the attribute, for example
`<see cref="Map&lt;T&gt;(List&lt;T&gt;)"/>`. Generic references name the
authored declaration. A constructor uses its source class name, for example
`<see cref="Price.Price()"/>`.

The checker reports a relative fragment path and a zero-based UTF-8 byte
offset for malformed markup (`PLDOC001`), duplicate or invalid sections
(`PLDOC002`), unresolved references (`PLDOC003`), ambiguous references
(`PLDOC004`), malformed reference syntax (`PLDOC005`), and sections beyond the SDK string limit (`PLDOC006`). An unattached
block never contributes content or diagnostics. Normal code generation
continues to treat comments as trivia. Request the documentation pass to check
and emit documentation.

## Emit a selected graph

Use `project-docs` from the installed SDK with its manifest hash. Repeat
`--select` for each qualified type to publish. Use the same entry, source root
and checksum-pinned `--source-libraries` references as project compilation.

```sh
"$sdk/bin/pipelang-sdk-tool" project-docs \
    --sdk-prefix "$sdk" \
    --sdk-manifest "$sdk/share/pipelang-model/sdk-manifest.json" \
    --sdk-manifest-sha256 "$manifest_hash" \
    --project-root "$project" --entry Price.pipe \
    --select Example.Price --output "$output/price-docs.json"
```

The v1 graph includes the selected types and their public members. A selected
symbol with no documentation has an empty `documentation` array. A link to a
checked symbol beyond the published surface carries `outside_surface` and an
empty `target`. Select a dependency type explicitly to publish its documentation
and make its links traversable. Dependency comments are read from the
checksum-admitted source library, which may be part of the installed SDK.
Documentation emission rechecks the current closure on every invocation. The
artifact is bounded to 4 MiB. It records the SDK and producer SHA-256, the closure fingerprint, relative
paths and hashes for published fragments, and the dependency pins fingerprint
when present. Publication is atomic, and a failed refresh leaves the previous
artifact with its original provenance.

## Consume the artifact

Add the installed `PipeLang.Documentation` and `PipeLang.Json` source
libraries to the project's SDK-pinned references. Give a
`DocumentationArtifact` a `JsonReader` and call
`Read(ByteBuffer artifact, CancellationToken token)`. The owned snapshot is usable
after the reader closes the JSON document. Use this path for graphs up to
256 KiB.

For larger graphs, begin a document with the same `JsonReader` and append
bounded `ByteBuffer` chunks in file order. Use `OpenDocument(document, token)`
to check the protocol and obtain a borrowed typed query view. Enumerate
`SymbolCount` through `SymbolAt`, look up an identity with `Find`, and traverse
links with `Follow`. Inspect each returned symbol's owner and sections to
enumerate documented members without materializing the whole graph. Close the
JSON document when querying finishes. A file host can supply the bytes without
a source tree. The reader bounds the input to 4 MiB, and the compiler bounds
individual symbol rows to 128 KiB for owned-value queries.

`DocumentationQuery.Find` returns an optional typed symbol by identity.
`DocumentedMembers` returns documented members of a selected type, in graph
order. `Summary` distinguishes an absent summary from an explicitly empty
summary. `Follow` returns an optional symbol and only follows resolved edges
whose targets are present. An unsupported protocol returns
`documentation.incompatible_version`. Invalid artifacts return read or shape
failures.

## Compiler integration

Tools can send `pipelang.documentation-project.v1` to `pipelang-modelc` with the
same `entry` and `modules` inputs as `pipelang.native-model-analysis.v1`. An
optional `select` array applies the public publication filter. An omitted or
empty selection gives the authorized editor snapshot with private declarations.
A source-check failure yields an incomplete graph with diagnostics and no
symbols. A documentation-check failure retains checked declaration rows and
represents each unresolved or ambiguous link without a target. The SDK
publisher requires a complete graph.

An editor can request the graph alongside semantic facts from the same check.
When `pipelang.native-model-index.v1` advertises
`"documentation_graph": "pipelang.documentation-graph.v1"`, pass
`"include_documentation": true` to `pipelang.native-model-analysis.v1`. The
response includes the unrestricted graph in `documentation_graph` when it fits
within the compiler's output budget. A checked project whose graph exceeds the
budget still returns its semantic analysis. A symbol that exceeds the SDK's
128 KiB query limit keeps its declaration and reports `PLDOC006` in the editor
graph. Its documentation and links are omitted.

Each `pipelang.documentation-graph.v1` symbol row includes `id`, `kind`,
`owner`, `qualified_signature`, `type`, parameter types and names, generic
parameters, `module`, `path`, declaration `offset` and `length`, and
`name_offset` and `name_length`. Symbol identities are nonempty, unique and ordered by UTF-8 byte
sequence. The SDK verifies that order when it opens an artifact. Type IDs use
the qualified authored type name. Member IDs use the qualified declaration signature.
Generic methods use the authored parameters in their ID. The graph includes
`checked_identities` for matching the semantic analysis method/callable IDs
and type IDs from the **same** compiler snapshot. Use the canonical ID across
project edits. Editor tools should fetch fresh aliases after source or
dependency changes. An unopened generic retains its linked declaration
signature. Checked aliases describe concrete specializations the program uses.

Each description section contains `kind`, `name` and `text`. References use a
zero-based section index and carry the original spelling, source offset and byte length,
resolution status, and target ID where available. Export tools can join
independently selected route or SDK metadata to these canonical declaration
IDs and use the typed descriptions without parsing the comments. Sections and
references retain authored order.
