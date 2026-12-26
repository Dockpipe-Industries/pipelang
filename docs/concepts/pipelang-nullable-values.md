# Ordinary-model nullable values

The ordinary-model source form is `T?`. `Optional<T>` and source `Some`/`None`
constructor calls are rejected; they are not accepted compatibility spellings.
The local Linux compiler, runtime and relocated SDK have passed qualification;
Windows, macOS and release qualification remain separate.

```pipelang
public Interface HeightSampler {
    Result<float32?,string> Sample();
}

public Class Heights {
    public pure Result<float32?,string> Read(bool present) {
        if (present)
            return Result<float32?,string>.Success(12f);
        return Result<float32?,string>.Success(null);
    }
}
```

A known nullable return, field, local, assignment or argument admits an owned
value as present and `null` as absent. This includes a Result's success payload,
collection elements and closed generic parameters. `null` never means zero,
default payload, Failure or Cancelled. Nonnullable values/references remain
nonnullable; there is no implicit unwrapping, raw pointer or unchecked access.

`HasValue` observes presence. `Value` retains the existing checked runtime
access: absence raises the same ExecutionFailure at the owning result boundary.
This is not a flow-sensitive compiler proof that a preceding HasValue dominates
the read. Nullable arithmetic requires explicit checked payload access.

The four Result states remain distinct: Success(value), Success(null),
Failure(exact error) and Cancelled(exact error). Native callbacks and propagation
must preserve those distinctions. A cancellation is never fabricated from a
message or converted into successful absence.

`T??` retains two layers; it is not flattened. `null` assigned to `int??` is an
absent outer layer. To represent a present outer layer with an absent inner
layer, give the inner expression its type first:

```pipelang
public Class Layers {
    public pure int?? PresentAbsent() {
        int? inner = null;
        return inner;
    }
}
```

Suffix `?` is parsed only in type positions; expression `condition ? a : b`
remains conditional evaluation with the same lazy arm ordering. Equality with
null is permitted when the other side supplies a nullable type. Null-to-nonnullable
assignment, implicit unwrapping, ambiguous overloads, untyped null equality,
malformed suffixes and excessive nesting are rejected diagnostically.

## Matching a nullable response

A nullable `switch` evaluates the input once and requires one `some(name)`
arm and one `null` arm, in either order. Only the selected arm runs. Control
continues after the switch when that arm finishes. There is no fallthrough
between arms.

```pipelang
public Result<int,FailureData> ReadRequest(bool choose, int mode) {
    switch (try ReadOptional(choose, mode)) {
        case some(number):
            return Result<int,FailureData>.Success(number);
        case null:
            return Result<int,FailureData>.Success(0);
    }
}
```

Here `ReadOptional` returns `Result<int?,FailureData>`. The existing `try`
operator forwards failure and cancellation before the switch. The two arms
handle successful replies. The compiler infers `number` as `int` and permits
it only inside the present arm. A nested nullable input loses one layer per
match. Matching a nullable object reference preserves its owner identity.

The binding captures the checked payload. Replacing the original field
leaves that binding intact and gives no proof about a later read of the field.
The compiler refuses implicit unwrapping, duplicate or missing cases, and
references to the binding in the absent arm or after the switch. Explicit
`.Value` keeps its runtime check.

## Matching Result and enum values

Use a `switch` on `Result<T,E>` when the method handles all three outcomes.
Use `try` when the method simply forwards failures and cancellation.

```pipelang
public Enum Delivery { Delivered, Rejected, Interrupted }

public pure Delivery Classify(Result<int,string> reply) {
    switch (reply) {
        case Success(code):
            if (code == 200)
                return Delivery.Delivered;
            return Delivery.Rejected;
        case Failure:
            return Delivery.Rejected;
        case Cancelled:
            return Delivery.Interrupted;
    }
}

public pure int Status(Delivery delivery) {
    switch (delivery) {
        case Delivery.Delivered:
            return 200;
        case Delivery.Interrupted:
            return 499;
        case Delivery.Rejected:
            return 403;
    }
}
```

A binding in `Success(value)` has type `T`. Both `Failure(error)` and
`Cancelled(error)` bind the original `E` in separate scopes. Omit the
parentheses to ignore a payload. For `Result<void,E>` write `case Success:`.
A successful nullable payload retains its own presence tag and can be
matched with another switch.

Enum patterns use the declared type and member name. Every member must
appear once, including when the enum has a single member. Adding a member
makes existing incomplete switches fail compilation. Members from another
enum are invalid even when their names match. Arm order is unrestricted.
The compiler bounds the sum of arm counts along a nested switch path at 96.

## Representation and prior qualification

The parser lowers `T?` to the existing internal optional type. Its identity text,
closed generic/native symbol mapping, runtime storage, object-domain codecs,
owned-value validation and C++ layout remain unchanged. User diagnostics format
nullable types as `T?`; identity and display are deliberately separate. The C++
runtime still names its internal carrier Optional and retains Some/None; that is
not a second accepted PipeLang source syntax. Historical frozen profile inputs
remain historical evidence, not compiler compatibility promises.

Tests migrate active ordinary-model fixtures, preserving existing assertions.
Concrete private test functions returning T? retain the former temporary-Value
lifetime/refusal cases; no extra constructor syntax or application helper policy
is introduced. The qualified local Linux SDK manifest SHA256 is
`54465c14d9f65c9f1c00f426f2ebcfc1e9a3ae42a262b9afc6225b06722abaf0`.
Its default campaign passed 303 contained units and audits, including runtime,
sanitizer and resource checks; repository check, historical response comparisons,
package and relocated installed consumers also passed. These local results do not
qualify Windows, macOS or a release.

## Switch qualification for [#94](https://github.com/Dockpipe-Industries/pipelang/issues/94)

Linux x64, local development SDK based on `e14cc9d2` with the exhaustive switch
changes. The installed object compiler produced debug and release executables
for the [two-file channel](../../workflows/test/assets/nullable-match/src/Protocol.pipe).
Both returned `42` after checking one read per request, the reply’s
request string, absence of a reply and absence of its nested status.
The transport exercise dispatches all three delivery enum members, handles
Success, Failure and Cancelled, checks the original error strings and
counts one fetch per outcome.
[Invalidated.pipe](../../workflows/test/assets/nullable-match/Invalidated.pipe)
failed at the unchecked return with `expected int, got int?` after an intervening reset.
The explicit binding is the only new narrowing mechanism.

| Artifact | SHA256 |
| --- | --- |
| Installed SDK manifest | `9d60e366630c34228e8e9284d0a5156d51697ebd993368453672ca019256c5cf` |
| Installed pipelang-objectc | `f71b776d756fcc21f3c79d6c10a1999e3388dd8fd749e3934cd2282c94175681` |

Use the locked DockPipe CLI with an absolute `DOCKPIPE_BIN` and LLVM llc on
the build tool path. Pin the manifest from the build receipt under test.
The values above identify this run. For a fresh build use its own digest.

```bash
"$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml
"$DOCKPIPE_BIN" --workflow-file workflows/check/config.yml
export PIPELANG_NATIVE_TOOLCHAIN_PROOF="$(realpath bin/native-current)"
export PIPELANG_MATCH_LLC="$(command -v llc)"
export PIPELANG_MATCH_SDK_SHA256="${SDK_MANIFEST_SHA256:?Pin the installed SDK}"
export PIPELANG_MATCH_PROOF="$(mktemp -d)/proof"
"$DOCKPIPE_BIN" --workflow-file workflows/test/nullable-match.config.yml
PIPELANG_NATIVE_TEST_SHARD=extended PIPELANG_NATIVE_FIXTURE_SELECTION="objects_source result_propagation" \
    "$DOCKPIPE_BIN" --workflow-file workflows/test/config.yml
PIPELANG_NATIVE_TEST_SHARD=compiler-models PIPELANG_NATIVE_FIXTURE_SELECTION=var_inference_project \
    "$DOCKPIPE_BIN" --workflow-file workflows/test/config.yml
PIPELANG_NATIVE_TEST_SHARD=projects PIPELANG_NATIVE_FIXTURE_SELECTION=native-numeric \
    "$DOCKPIPE_BIN" --workflow-file workflows/test/config.yml
```

The extended compiler oracle requires diagnostics for missing and duplicate
arms, missing bindings, incompatible subjects, foreign enum members, invalid
void payloads and out-of-scope names.
Object and Result fixtures exercise alias mutation, single evaluation,
failure and cancellation with the original error payload.
