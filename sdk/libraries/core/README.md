# PipeLang.Core

Reference the installed source library by manifest digest and import
`PipeLang.Core`. A method can require `where T : IEquatable<T>` and call
`value.Equals(other)` with a statically checked operand. A class must explicitly
implement the closed contract with a public pure method. An identically named
method alone does not establish conformance.

The declaration opts into intrinsic equality for bool, int and string. Existing
operators keep their ordinary semantics, including class identity and structural
record comparisons. Custom equality does not change collection hashing. Before
using a custom equivalence relation for hashed keys, ensure equal keys have equal
hashes. Supply the sentinel and track absence separately. No default value is
constructed by the contract.

The installed consumer lives under `tests/native-models/typed-equality`.
Run `workflows/test/contracts.config.yml` through the locked DockPipe on Linux x64.
Set PIPELANG_CONTRACTS_SDK, PIPELANG_CONTRACTS_SHA256 and PIPELANG_CONTRACTS_LLC
to the absolute SDK prefix, manifest digest and absolute llc path. Supply the
qualified PIPELANG_NATIVE_RUNNER and PIPELANG_NATIVE_RUNNER_SHA256.

To regenerate the source inventory from the repository root, run

```sh
digest=$(sha256sum sdk/libraries/core/src/IEquatable.pipe | cut -d' ' -f1)
jq --arg digest "$digest" '.sources[0].sha256 = $digest' sdk/libraries/core/library.json > sdk/libraries/core/library.json.new
mv sdk/libraries/core/library.json.new sdk/libraries/core/library.json
```

The installed source-library loader checks this digest against the source.
The Linux qualification compares the release machine code for direct and
constrained integer helpers with identical call shapes. It also rejects
unresolved runtime calls in either object. This measures dispatch overhead
for that specialization only. String storage and user code can have their
own costs.

The measurement client alternates the order of nine direct and constrained
runs of one million comparisons each. It checks the result count and reports
median elapsed time without enforcing a noisy wall-clock threshold.
