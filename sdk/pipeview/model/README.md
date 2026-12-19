# Experimental native ordinary-model SDK

PipeLangModel 0.1.0 is the C++20 SDK for ordinary typed models and compiled
views. The default root workflows build, test and package it. Unused historical
Go/Core/source-v1/v2 implementations have been retired.

The opt-in [native project contract](../../../docs/concepts/pipelang-projects.md)
discovers conventional source roots and resolves normal module imports without
authored source/export JSON inventories. `public model Class` declares an existing
transactional root; ordinary public types retain object/value semantics and receive
stable module-qualified native names. The SDK exposes PROJECT_ROOT/SOURCE_ROOT/ENTRY
and retains old protocols for explicit compatibility fixtures.

[Source dependency composition](../../../docs/concepts/dependency-injection.md)
adds explicit `Startup.pipe` registrations, checked construction, owned resource
cleanup and scoped async service calls. Its ownership and platform limits are documented
separately from ordinary manual construction.

The native compiler owns class/record/enum typing, method effects, checked integer
arithmetic, transactions and structured host-service async/await lowering. The
native view compiler resolves public model fields and pure getters/actions into
typed adapters. Neither compiler recognizes application verbs such as Save/Revert.
The installed runtime owns bounded tasks, cancellation, creator-thread delivery
and teardown. The C++ host implements explicitly injected typed services only.

Build through the default root workflow, then consume the installed SDK under
`bin/native-current/sdk` with `find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)`.
C++ containment and regression oracles are documented in
[validation](../../../docs/agents/core/validation.md).

No compiler discovery, latest-version lookup or Go fallback is performed.

Declarative PipeView documents and style fragments use `.pview`; ordinary models
remain `.pipe`. `pipelang_add_model_bindings` accepts `.pview` and native typed
PipeView XML `.pxml` VIEW paths, while ordinary project discovery continues to
index only `.pipe` files. `.vpipe` is unsupported. Unrelated XML retains `.xml`.
The [XML contract](../../../docs/concepts/pipeview-native-xml.md) distinguishes
native typed views from frozen historical source-v2 fixtures.

Views bind ordinary model members, for example `bind model.draft.playerName` and
`bind model.CanSave()`, and reference typed methods such as `clicked: model.Save`.
Generated dispatch uses the reusable ForgePipe event-admission boundary and
projects values/enabled properties atomically. Inspection uses the last committed
projection, including its availability and explicit sensitive-value redaction.
Raw rendering state is not a sanitized inspection report.

The implemented headless capability includes owned records/enums, Result,
Optional and collection values; stateful classes; pure properties; transactional
helper composition; typed host and local async/await; lexical blocks/iteration;
and structured Error/throw/catch/finally handling. The
[composition and parallel contract](../../../docs/concepts/pipelang-native-model-composition.md)
adds explicit v2 source modules, exact overloads, closed generic records/methods,
joined parallel foreach, explicit shared Atomic cells, shared ConcurrentDictionary/
ConcurrentQueue/ConcurrentStack handles and common owned collections.
[Scoped lock and SemaphoreSlim](../../../docs/concepts/pipelang-synchronization.md)
add automatic lock release, explicit permits and cancellable owner-polled async
waiting without occupying the host-service worker. Request, specialization,
ownership and shared worker budgets remain bounded.

Owned `FixedArray<T,N>` values, conventional `for` loops and conservative native
numeric eligibility are documented in the
[model compiler source contract](../../../src/native/model-compiler/README.md).

The [source-object capability](../../../docs/concepts/pipelang-objects.md) adds
explicit v3 model exports, ordinary reference-identity instances and source
Interface dispatch. Owner-confined graphs preserve alias identity, constructor
savepoints and shared-scope async calls. Records/public model snapshots remain
owned; native owner-bound reference results remain live handles. Model manifest
v2 is explicitly refused by the native view compiler and SDK view-binding helper
until independently qualified.

General asynchronous disposal, asynchronous finally and broader task orchestration
remain unsupported. Source composition supports explicit synchronous cleanup
contracts; it does not add a universal disposal convention to ordinary objects.
The optional view bridge explicitly refuses modules, specialized generics and
overloaded methods/constructors until independently qualified. Existing consumer
evidence remains limited to its recorded scope; this is not complete .NET API
compatibility or cross-platform release qualification.

The native view compiler additionally supports explicitly selected, view-scoped
[typed styles](../../../docs/concepts/pipeview-styles.md): typed tokens, bounded
inheritance and explicit overrides lower to existing adapter style properties.
This does not add renderer dependencies to the compiler/runtime or change model
and action semantics. Unstyled source retains its prior generated artifacts.

`STYLE_INSPECTION` on `pipelang_add_model_bindings` opts into the versioned
[authored style descriptor](../../../docs/concepts/pipeview-style-inspection.md).
It adds an atomically published `style.json` covered by the binding receipt.
Default generation still owns exactly five outputs. The descriptor contains
resolved authored values; it is not an effective runtime-style report.

## Headless model generation

Engine and domain code can compile an ordinary model without authoring a view:

```cmake
find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
pipelang_add_model(contact-policy
    MODEL "${CMAKE_CURRENT_SOURCE_DIR}/ContactPolicy.pipe"
    NAMESPACE contact_policy
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated/contact")
target_link_libraries(engine PRIVATE contact-policy)
```

This generates `Model.hpp`, `model.json` and `bindings.json`. It does not compile
or generate a view, discover Python, or introduce a renderer/UI dependency. The
native `pipelang-sdk-tool model-bindings` command verifies the selected model
compiler against the exact installed SDK manifest before and after compilation,
then publishes owned outputs atomically. Failed compilation preserves the prior
published directory; unowned files cause refusal. Receipts use
`pipelang.native-model-artifacts.v1` and contain only the selected model source,
compiler and generated file hashes.

The existing `pipelang_add_model_bindings` interface continues to require a model
and view. Types unsupported by the view bridge, including binary32, remain
explicit refusals there. A controlled consumer must select and verify its exact
SDK identity; the package version alone does not authorize mutable SDK selection.

Ordinary-model nullable source uses `T?`, typed values and `null`; the old Optional generic source spelling is rejected. Internal runtime Optional storage and checked access remain unchanged. See [nullable values](../../../docs/concepts/pipelang-nullable-values.md); owning compiler/runtime/SDK qualification is required.

## Optional foreign native dependencies

SDK installs also provide `PipeLangNativeDependencies` for explicit Rust static
libraries, Go C archives, C# NativeAOT shared libraries and C/C++ CMake libraries.
See [the native dependency contract](../../native-dependencies/README.md). These
optional profiles add no required Rust/Go/.NET toolchain to the compiler itself.
Only a C ABI crosses this boundary; `.pipe` is still compiled by the native
PipeLang compiler, not translated into another language by these profiles.

### Experimental view backend selection

`pipelang_add_model_bindings` accepts `VIEW_BACKEND` (SDK tool
`bindings --view-backend`). Omission preserves the existing `forgepipe`
adapter. The separate `native` and `html` outputs share the checked view
parser and typed model resolution. Use distinct output directories and
targets. Each emits a different ModelView.hpp for the selected host.

The [button example](../../../examples/pipeview-button/README.md) covers one
root Button with a nonempty label, explicit width and height of at least
12, no sensitive flag or selected style and a synchronous zero-argument clicked action.
Unsupported views and backend names fail generation. Native emits drawing
calls and input methods. HTML emits a semantic submit button. Neither links
ForgePipe, GTK or Qt. Existing [Qt bindings](../../../docs/concepts/pipelang-qt-model-bindings.md)
wrap a model manifest in a QObject. Selecting Qt for the same view declaration
remains planned.
