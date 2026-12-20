# Current native repository status — 2026-10-31

## Priority backlog: implement ForgePipe in PipeLang

Status: required; incomplete. This takes precedence over the historical native
migration and optional editor work recorded below.

1. Inventory authored C++ responsibilities in ForgePipe and MesaMoto separately
   from generated compiler output, third-party code and frozen reference tests.
   Map each engine responsibility to its PipeLang owner and identify concrete
   missing language capabilities. Do not infer blockers from implementation
   language alone or label unimplemented support as impossible.
2. Develop and independently qualify the missing general PipeLang capabilities,
   including external API interoperability, data layout, resource lifetime and
   execution capabilities where the inventory demonstrates a need. Do not use
   engine-specific compiler opcodes, manual unrolling or C++ fallback services.
3. Implement ForgePipe responsibilities in PipeLang in verified engine-owned
   slices. Keep deterministic behavior, cancellation/error identity, publication
   ownership, resource limits and existing assertions. Preserve reference code
   until replacement behavior is qualified; avoid maintaining two production
   implementations as the destination.
4. Publish each qualified development SDK through the existing exact installed
   package boundary, then adapt and qualify MesaMoto as its consumer. Preserve
   game tuning, content and independently runnable delivery.
5. Accept completion only with a checked authored-source inventory demonstrating
   that engine and game implementation is PipeLang, plus language, engine,
   installed-consumer and native interactive proof. Compiler-generated native
   artifacts are allowed; handwritten C++ engine services hidden behind bindings
   are not completion. Any remaining native implementation must be identified
   honestly as unfinished migration rather than an implied exception.

Retain useful behavioral fixtures and workload inputs. Reuse compiler/backend
resource measurements only where their inputs and relevance remain valid;
performance and sanitizer results for the mixed implementation do not qualify
the replacement. Record measured token/time costs only when available rather
than inventing a waste percentage.

The owner retired unused Go/Python implementations and historical executable
profiles. The default build/check/test/package path is C++ and DockPipe. Earlier
Go reference and publication plans below are historical evidence, superseded by
[the native toolchain task](tasks/native-toolchain-20261030.md). Native language
fundamentals remain the priority; broader language coverage, native UI, other
platforms and publication still require their own qualification. Do not recreate
retired profiles solely to preserve an old inventory.

# Backlog and migration direction

## Language direction

Agreed direction, renewed 2026-10-30: PipeLang is a modern object-oriented
language with familiar C#/Java-style readability and expressiveness, designed
for humans and AI. Mature C# features such as foreach/iteration, generics,
interfaces, pattern matching, lambdas, async/await and structured resource
disposal are design references to evaluate with judgment. This is not a mandate
to clone every feature, and this direction does not claim those features are
implemented or authorize their implementation together.

Real consumer needs should drive coherent, broadly useful language capabilities.
When a missing feature would materially worsen application code, prefer defining
and implementing that capability over special cases, duplicated logic, manual
unrolling or awkward helper methods whose only purpose is fitting the current
subset. Preserve cohesive application responsibilities. Bounded compiler slices
are verification steps toward that language, not its destination or a reason to
accept poor consumer architecture.

AI-first means clear semantics, strong types, explicit effects and failures,
useful diagnostics and inspectable behavior without sacrificing code that humans
can read and maintain. As real consumers need async/parallel work, define task
ownership, cancellation, failure propagation, cleanup, bounded concurrency and
result ordering together. Scheduling syntax alone is not a complete capability.
General language/foundation owners provide these semantics; UI and engine
adapters consume them instead of inventing private substitutes.

New compiler/runtime capabilities should be implemented in C++ first. Avoid new
Go implementations whose only consequence is another port later. Existing Go
remains the reference for already implemented behavior; changes to shared
semantics and IR remain deliberate. Use independent correctness oracles and
consumer evidence for genuinely new behavior rather than automatically building
a duplicate Go implementation. Continue preserving frozen compatibility,
resource bounds, explicit backend selection and fail-closed admission. Capability
records must distinguish planned support from implemented and qualified support.

The [2026-10-30 consumer architecture audit](../research/pipelang-consumer-architecture-audit-20261030.md)
found existing action/model and schema-copying debt. Its typed action bridge,
generated snapshots/event entrypoints, shared property/status/error projection
and typed material helper calls now have focused native/installed-consumer proof;
see [the native remediation record](../research/pipelang-native-models-20261030.md).
Terminal root compatibility checks passed; the consumer audit is closed at the
recorded focused Linux/headless/installed-SDK scope. This does not claim broad
language, graphics, platform or full-suite acceptance.

## Developer foundation cleanup — selected priority, 2026-11-11

The owner prioritised language/framework foundations before more Cloud porting:
byte iteration, callable/LINQ semantics, lossless Result propagation, typed request/
concurrency contexts, generated codecs and SDK-based persistence/migrations. We are
integrating existing persistence tooling, not building an ORM. Required dependencies
must support commercial/proprietary applications without royalties, revenue caps or
application-source publication requirements; existing notice obligations remain.

[Developer foundations](tasks/developer-foundations-20261112.md) owns the ordered
scope, current capability audit, licensing/provider boundaries and qualification.
Sequential ByteBuffer iteration, general Result propagation and the owning common
Result interface have local native/WASM qualification. Captured context ownership,
stale-publication guards and generated Qt operation receivers now have local
native, sanitizer, actual WASM and Cloud browser consumer qualification in the same
foundation task. General lambdas, LINQ/query-provider
translation, generated codecs and persistence SDK integration remain planned.
This does not lift SDK budgets or claim complete async effect/transaction semantics.

## Authored testing framework — implemented subset, qualification continuing

The installed source library now supports typed synchronous/asynchronous unit and table
tests, stable registration and source-owned lifecycle assertions. The
[testing task](tasks/source-testing-framework-20261114.md) owns current Linux installed-consumer
and host-journey qualification and remaining work. F31/C7 are incomplete: property generators,
shrinkers, seeds, effect/schedule replay, debugging and full platform qualification remain open.

## Build artifact disk budgets

Track peak and retained disk use for compiler, SDK, and installed-consumer
builds across clean, incremental, branch-switch, and interrupted runs. Use
DockPipe to report profile-specific budgets in CI and provide dry-run cleanup
for build-owned outputs. Preserve retained evidence and release artifacts.
Track the shared compiler and SDK work in [PipeLang #73](https://github.com/Dockpipe-Industries/pipelang/issues/73)
and consumer coverage in [PNP #23](https://github.com/Dockpipe-Industries/pnp/issues/23).

## Deferred: compiler-enforced real-time-safe execution

The [real-time execution feature request](tasks/realtime-safe-execution.md) is
recorded for investigation and implementation during the **NAM Tone Deck port**;
it does not change the current engine-first priority. No real-time safety profile
is implemented or qualified by this backlog entry.

Start with a practical allocation-free audio-callback profile, then investigate
non-blocking execution and explicit native contracts before porting and measuring
NAM audio paths. Requirements include transitive call analysis (including indirect
dispatch), compiler-generated allocations and runtime interactions, preallocated
state and safe cross-thread transfer/reclamation, actionable call-chain diagnostics,
and generated-code plus realistic audio validation. Unknown calls must not silently
bypass restrictions; asserted native contracts remain distinct from compiler proof.
The task preserves the full request, pre-implementation investigation, five proposed
phases and acceptance criteria. Allocation freedom, lock freedom and measured
callback latency do not establish hard-real-time guarantees.

## Native migration and current evidence

The [direct native compilation contract](../concepts/pipelang-direct-native.md)
owns the machine-code production target, compatibility rules and acceptance
evidence. `pipelang build` defaults to native executables. `pipelang-modelc`
continues to generate C++ models for reference and compatibility use.

The earlier ecosystem-wide C++ rewrite direction is superseded for ForgePipe
and MesaMoto by the PipeLang engine-first requirement above. The current C++
compiler/runtime is bootstrap infrastructure; its implementation language does
not authorize handwritten C++ engine or game services. Existing native compiler
work and generated C++ remain usable while PipeLang is developed to own engine
implementation.

The intended end state is a native compiler and build path that does not require
Go for ForgePipe application delivery. The lexer, bounded view parser and
admitted-Core C++ emitter remain explicit native components of the legacy pipeline.
The separate C++20 ordinary-model compiler owns its source parsing, semantic/type
analysis and native generation. Legacy Core/Application IR lowering and existing
Go SDK orchestration retain their current owners. Port these responsibilities behind defined contracts and equivalent
consumer coverage before retiring the reference path. Broader C++ language
coverage follows the coherent capability direction above and remains a prerequisite; this is not a completed migration.

Before moving any boundary to C++, define its public contracts and fixtures,
implement one coherent responsibility, prove source and generated artifact
compatibility, measure relevant resource costs and preserve the previous
implementation until equivalent consumer coverage passes. Keep native hosts and
language semantics separate; choose stable SDK interfaces for consumers.

Follow-up work includes publishing versioned Go SDK and CLI releases, qualifying
standalone distribution channels, running the complete contained compiler suite
in the independent repository, and measuring independent build times against
the extraction baseline. These remain separate from the source extraction.

The 2026-10-30 standalone compiler attempt completed 8,504 of 8,914 planned
units with no completed-unit failures before its storage guard stopped it.
The remaining 410 units are unqualified; this is not complete conformance or
accepted storage-budget proof. Retained attempts, the two narrowly repaired
harness issues and current limits are recorded in
[the first-consumer task record](tasks/forgepipe-first-consumer-20261030.md).

- Qualify the standalone release archives on supported native platforms, then add Homebrew and OS package registry delivery using the same immutable artifacts. Registry publication and signing credentials require explicit operator setup.


The first bounded C++ emitter port is implemented as an explicitly selected
experimental companion. Go remains the frontend and default/reference emitter.
See [the port verification record](../research/pipelang-cpp-emitter-port.md) for
matched generated bytes, contained value/trace checks and the installed ForgePipe
UI proof. Broader language, ABI, platform and performance qualification remain
follow-up work.

An additional explicitly selected
[binary64 comparison profile](../research/pipelang-cpp-float64-comparison-profile.md)
preserves IEEE host comparisons through both emitters. It qualified the initial
ForgePipe material-admission opt-in; default pilot output and engine behavior
remain unchanged. Installed default/Go/native SDKs matched 5004 public
material cases exactly. This does not add floating arithmetic or a general
floating-point backend.

The additive [binary64 conditional-value profile](../research/pipelang-cpp-float64-conditional-profile.md)
adds typed conditional values and returns over existing source/Core semantics.
ForgePipe's current material opt-in selects it for restitution minimum alongside
four existing admission predicates. It preserves first-operand ties and signed
zero; it adds no arithmetic or source-language feature. This checkpoint retains
the established Go emitter as an exact-artifact reference, not as a requirement
to duplicate future new language/runtime capabilities in Go.


The tokenization slice is implemented in C++ behind explicit selection.
The unchanged Go lexer remains the reference/default and the Go parser and
semantic pipeline consume the native token stream through a checked value
boundary. The lexer and emitter share one internal process transport; source
admission and language contracts remain owned by the existing compiler.

See [the lexer slice verification record](../research/pipelang-cpp-lexer-port.md) for acceptance evidence and limits.

The bounded PipeView source syntax parser is also implemented as an explicitly
selected C++ companion. Go retains token/foreign-AST admission, semantic checking
and default parsing. Source declarations, spans, diagnostics and generated
artifacts match the reference; selected process failures refuse without fallback.
See [the parser contract and evidence](../research/pipelang-cpp-view-parser-port.md)
and [the installed consumer checkpoint](tasks/forgepipe-first-consumer-20261030.md).
XML conversion remains on its existing explicit path; native parser selection
refuses XML in this slice.


The current Counter/settings consumers use the C++-first ordinary model SDK
instead of the old closed Set/Save/Revert runtime. The former source-v2/Go state
model remains explicit compatibility evidence. New models own their state,
transactional methods and one authored async/await Save, while generated bridges
own typed transport/projection. Structured host awaits were the original boundary. The additive
[fundamentals checkpoint](tasks/language-fundamentals-20261030.md) now owns
binary64, Optional/List values, lexical blocks, bounded iteration and local async
composition. The [structured failure/cleanup continuation](tasks/language-failure-cleanup-20261030.md)
adds owned Error, throw/rethrow and try/catch/finally, including awaited recovery
and bounded cleanup. Source resource disposal, asynchronous finally and broader
task orchestration remain unsupported. Consumer porting stays paused while
compiler work continues.

The [composition and parallel contract](../concepts/pipelang-native-model-composition.md)
adds explicit v2 source modules, exact method/constructor overloads, closed generic
records/methods, joined parallel foreach, explicit shared Atomic cells and owned
Array/Dictionary/HashSet/Queue/Stack/KeyValuePair values. Worker safety, cancellation,
normal/cleanup budgets and specialization limits are checked independently.
View bindings refuse these new composition shapes pending separate qualification.
Generic classes/interfaces, constraints, inference, package distribution and
broader task orchestration remain planned; .NET API compatibility is not claimed.

The [concurrent collection continuation](tasks/language-concurrent-collections-20261030.md)
adds shared ConcurrentDictionary/ConcurrentQueue/ConcurrentStack handles with
linearizable operations and owned snapshot iteration. Shared effects persist
outside ordinary rollback; explicit ownership and pure/host-transport restrictions
remain enforced. The [source synchronization continuation](tasks/language-synchronization-20261030.md)
adds dedicated Lock/scoped lock and SemaphoreSlim with owner-polled async waits.
Arbitrary Monitor/object locks, callback factories and channels remain separate
capabilities.

The [source-object contract](../concepts/pipelang-objects.md) adds explicit v3
exported model roots, owner-confined reference-identity class instances and
source-defined interfaces. Traced graph versions preserve alias identity,
constructor savepoints and rollback across synchronous/async composition under
existing call/effect budgets. Native owner-bound reference results are supported;
public root snapshots remain owned and manifest v2 is refused by the view bridge.
Source-interface inheritance now composes contracts with deterministic diamond
merging and transitive upcasts; inherited dispatch retains the same owner/effect/
call limits. Single-class inheritance now adds inherited physical state,
base constructor chaining, protected access and explicit virtual/override dispatch
under the same v3 identity, transaction and closed-analysis bounds. Generic classes/interfaces, source downcasts and
frozen graph snapshots remain unsupported. Consumer porting stays paused.

## PipeView: modular typed UI roadmap

Status: design direction agreed on 2026-10-28. A bounded PV-01 foundation now
introduces experimental Go SDK declaration and ForgePipe transport packages;
see [the first-slice record](../research/pipeview-package-boundary.md). The next
bounded slice adds an opt-in PipeLang view source profile and a small
settings consumer; see [the syntax record](../research/pipeview-source-syntax.md).
The typed action/Save slice now adds an explicit v2 profile and a PipeLang-owned
settings showcase; see [the Save record](../research/pipeview-settings-save.md).
Full PV-01/PV-02 acceptance remains pending.
PipeView is the PipeLang UI framework. The legacy bounded source profiles and explicitly selected native ordinary-model
bridge are implemented. Richer styles, general composition and remaining UI
roadmap syntax continue to be planned; they are not implied by this checkpoint.
Go remains the compiler reference while the bounded C++ port continues. This
roadmap does not promote the existing ForgePipe JSON UI prototype to PipeView.

### Package ownership and dependencies

Keep the compiler, standard libraries and optional packages in the PipeLang
repository, with explicit public APIs, dependency declarations and focused tests.
A shared repository does not mean a single mandatory runtime or dependency set.
Apply these boundaries as each slice is built; do not broadly relocate existing
code or create empty packages just to match this plan. Package names below are
provisional until the package/import and distribution contracts are selected.

| Proposed package or module | Responsibility | Dependency boundary |
| --- | --- | --- |
| `pipelang.ui.core` | Typed view contracts, component identities, bindings, actions, capabilities and semantic inspection contracts | Backend independent; no Qt or ForgePipe runtime |
| `pipelang.ui` | Public component/composition API, reusable controls and layout | Depends on UI core; no mandatory backend |
| `pipelang.ui.styles` | Typed styles, tokens, exposed component parts, states and explicit override rules | Shared by both authoring formats and adapters |
| `pipelang.ui.markup` | Optional XML frontend and conversion with declarative PipeLang views | Lowers to the shared typed view representation; no second UI runtime |
| `pipelang.ui.qt` | Qt rendering, generated typed state/action bridge, QML integration and Qt import interoperability | Explicit optional Qt dependency; preserves the existing Qt boundary contract |
| `pipelang.ui.forgepipe` | ForgePipe rendering/input adapter and capability mapping | Consumes versioned public ForgePipe SDK contracts; no engine implementation in this repo |
| `pipelang.ui.testing` | Mount fixtures, typed interaction APIs, deterministic scheduling and failure evidence | Shared behavioral contracts; backend-specific harnesses remain with their adapters |
| `pipelang.ui.tooling` | Development inspection protocol, diagnostics, preview and reload coordination | Development-only integration over shared compiler/runtime contracts |

These are responsibility boundaries, not a requirement for eight independently
released artifacts immediately. Keep public dependency direction acyclic. Share
contracts without duplicating compiler semantics, state logic or renderers.
General-purpose state, Result, cancellation, ownership and async semantics belong
in language/foundation or standard-library owners, not a private UI dialect.
UI packages consume those capabilities as their prerequisites become accepted.
Headless consumers must be able to build without UI packages or native backends;
selecting one backend must not implicitly require another. Runtime and language
compatibility requirements must be distinct from exact reproducible release pins.

### Design contracts

- Primary authoring is declarative PipeLang component syntax. Optional XML uses
  the same component/property/action types, styles, diagnostics and capabilities.
  Neither format is a more powerful mode. Existing Qt/QML authoring remains a
  supported integration path through the typed bridge; arbitrary QML is not
  promised to translate to ForgePipe or PipeView markup.
- Both view formats lower to one typed representation whose relationship to
  existing Application IR must be defined before introducing any new schema.
  Round-trip conversion covers the agreed declarative subset: components,
  properties, bindings, named action references, conditions, lists and reusable
  components. Application logic stays in ordinary PipeLang. Test semantic
  equivalence; perfect whitespace/comment preservation is a separate tooling
  decision. Refuse unsupported conversion rather than silently losing behavior.
- PipeView styles are their own language with familiar CSS/SCSS-like structure,
  nesting, theme tokens, component parts and interaction states. They are not
  SCSS-compatible. Type-check properties, units, tokens, parts and states;
  specify scoped application and explicit precedence. Avoid unrestricted global
  selectors and implicit cascade/specificity behavior. Specify bounded layout
  rules and backend capability refusals rather than silently approximating them.
- State and actions are strongly typed. Bindings are pure reactive reads;
  edits go through checked actions. Define invalidation, batching, subscriptions,
  view/model ownership, cancellation and thread dispatch explicitly. Fallible
  operations preserve Success, Cancelled and Failure outcomes. Do not infer a
  GC strategy or performance guarantee from the UI syntax.
- AI and test automation are first-class consumers of the same versioned semantic
  inspection contract: stable IDs, roles, accessible names, typed values,
  available actions, enabled/validation state and pending work. Automation uses
  real interaction/action paths. Inspection and automation access are explicit
  host capabilities, with sensitive values redacted and development endpoints
  excluded from production by default.
- Tests inject clocks, services and scheduling; await defined action and render
  completion instead of arbitrary sleeps. Capture semantic trees, action results,
  relevant state transitions, logs and screenshots on failure. Shared behavioral
  tests complement native input, focus, accessibility and rendering tests.
- Hot reload compiles and validates a candidate before applying it atomically;
  invalid edits preserve the working view and show diagnostics. Keep application
  state separate from disposable views. Preserve compatible state, stable control
  identity, focus and scroll; reconcile subscriptions and cancel retired view work
  without replaying side effects or accepting stale completions. State/schema or
  native ABI incompatibilities require explicit migration or a reported rebuild/
  restart. No blanket promise of arbitrary native-code replacement.

### Ordered delivery backlog

The bounded package foundation is implemented; the remaining acceptance work in
all items below is pending. Each slice needs a bounded contract, independent
acceptance evidence and updated capability documentation before expansion.

- [ ] **PV-01 — Package and dependency contract.** Define import/export visibility,
  package metadata, dependency resolution/version compatibility, optional native
  dependencies and distribution units using existing compiler/SDK mechanisms where
  possible. Map foundation prerequisites and decide shared view representation
  ownership. Prove a headless consumer does not acquire Qt/ForgePipe dependencies,
  and each adapter can be selected independently. Record public interfaces and
  ownership as modules are implemented.
- [ ] **PV-02 — Typed settings-screen vertical slice.** The bounded source profile
  and player-name/VSync/Revert consumer are locally implemented and verified;
  [the profile](../concepts/pipeview-source.md) defines their explicit limits.
  The original source-v2 Set/Save/Revert model and background worker remain
  compatibility evidence; their earlier records describe that historical profile.
  Current Counter and settings consumers use the C++-first ordinary model SDK:
  source methods own edits, validation, saved/draft snapshots and status, while one
  authored async/await Save handles typed host success, failure and cancellation.
  Generated snapshots and event entrypoints replace application schema copies and
  dispatch switches. Shared pure projections drive availability and inspection.
  Exact installed native consumers and lifecycle/sanitizer checks pass at the
  focused scope in the [remediation record](../research/pipelang-native-models-20261030.md).
  The percent stepper remains a percent control. Storage retains legacy v1 reads,
  v2 writes and atomic persistence. Interactive rendering, physical input, richer
  controls and broad language coverage remain unqualified.
  Continue primary view syntax
  and typed state/actions, enum choices, checked volume, resolution, VSync,
  validation, dirty state, Save/Revert/Cancel, single-flight async save and typed
  error feedback. Save validates and captures a draft snapshot. Test success,
  failure, cancellation, teardown and stale completion. Replace hand-authored JSON
  at the authoring boundary with compiler-checked components/bindings; retain any
  necessary serialized backend artifact as generated transport.
- [ ] **PV-03 — PipeView styles.** The initial native view-scoped typed style
  foundation now supports named themes, length/color tokens, inheritance and
  explicit overrides against the existing ForgePipe style profile; see the
  [capability contract](../concepts/pipeview-styles.md). Focused headless
  settings/draw-layout and compatibility proof is recorded in the
  [task](tasks/pipeview-styles-20261030.md). Full acceptance remains pending.
  Continue grammar, property/unit types, theme
  tokens, scoped reuse, explicit overrides, component parts, interaction states
  and layout capabilities. Prove small visual edits without changing actions or
  state, and clear diagnostics for misspelled/unsupported properties and states.
- [ ] **PV-04 — AI/testing contracts alongside the first controls.** Native
  tooling now has an explicitly selected [authored style descriptor](../concepts/pipeview-style-inspection.md)
  with typed resolved values and an atomically published SDK sidecar. Default
  response/artifact compatibility is retained; this is compile-time metadata,
  not an effective runtime style or complete semantic-tree acceptance claim.
  See its [qualification record](tasks/pipeview-style-inspection-20261030.md).
  The first
  managed-view inspection and typed Go widget-harness slice is locally accepted:
  default value redaction, checked action wiring, explicit completions and native
  conformance are recorded in [the inspection proof](../research/pipeview-inspection-testing.md).
  These modules stay compiler/renderer-free; no developer endpoint is enabled.
  The optional view compiler now exposes structured XML admission failures and a
  versioned JSON failure mode for automation; see the
  [diagnostic contract](../concepts/pipeview-markup.md#machine-readable-failures).
  Continue the
  versioned semantic tree, stable identity and typed interaction API with fixture
  clocks/services, deterministic completion and failure artifacts. Prove one
  settings behavior suite over the shared model and selected backend adapters;
  test refusal, sensitive-value handling and absence of development endpoints in
  production builds. Do not defer automation hooks until after control design.
- [ ] **PV-05 — Qt/QML and ForgePipe integration.** Generate checked Qt mappings for
  the settings types and actions; qualify value conversion, thread/lifetime rules,
  notifications and errors against the existing Qt boundary. Prove an existing
  QML screen and a PipeView-authored screen share the same settings logic. Qualify
  the ForgePipe adapter using the installed SDK and native visible settings UI,
  with explicit capability differences. Include keyboard, focus, accessibility
  and rendering checks; offscreen/model tests alone are insufficient.
- [ ] **PV-06 — Optional XML frontend and conversion.** The bounded settings
  profile now has an optional XML frontend and checked semantic conversion in
  both directions; see [the XML contract](../concepts/pipeview-markup.md). It uses
  the existing typed checker/runtime and explicit build-time format selection.
  XML syntax errors identify authored byte offsets. Typed semantic diagnostics
  now map to the authored element opening tag, retaining generated-source related
  context; attribute-level mapping remains pending. Expand to documented
  conditions/lists/custom components only with equivalence tests. Reuse all core
  styles, state/action and backend machinery. Treat Qt `.ui` import as a separate,
  explicitly scoped interoperability feature, not PipeView XML compatibility.
- [ ] Use the [language replacement contract](../concepts/pipelang-foundation-contracts.md#live-script-replacement)
  and [PipeView acceptance cases](../../sdk/pipeview/model/README.md#live-view-and-logic-replacement)
  for PV-07 and PV-08. Developer opt-outs apply to indirect edits too.
  Deliver [localized bindings](../../sdk/pipeview/model/README.md#localized-text-and-accessible-names)
  incrementally with touched UI.
- [ ] **PV-07 — Transactional style/view hot reload.** Start with styles and
  declarative structure while retaining unsaved settings, compatible focus/scroll
  and live model identity. Test invalid edits, removed controls, subscription
  cleanup, pending actions and stale results. State which edits reload, migrate,
  rebuild or restart; report failures clearly.
- [ ] **PV-08 — Incremental logic rebuild and broader qualification.** Establish
  measured rebuild latency and resource baselines, then consider safe action-code
  replacement with explicit compatibility/lifetime constraints. Qualify supported
  platforms, packaging and release profiles separately. Production uses compiled,
  checked artifacts and does not require a development reload service.

Current acceptance records remain the C++ emitter/lexer records above. PipeView
planning does not change their qualification limits or select the next compiler
port slice. Use installed DockPipe for development workflows; leave its repository
alone. PipeLang/PipeView remain open source; optional adapters do not relicense
ForgePipe, MesaMoto or inherited third-party material.

## Owner-requested dependency injection module

The [dependency-injection task](tasks/dependency-injection-20261108.md) records the
requested reusable typed container/composition capability for PipeLang web and
native applications. Source registrations, checked graphs and the initial typed
synchronous factory/scope profile, fallible source factories, owned synchronous
resource cleanup and scoped async methods are locally qualified, including real
Cloud access and headless WASM consumers. General async factories/disposal and
other native platforms remain outside this qualification. Cloud-specific containers and
unchecked service locators do not satisfy this objective.

The separately approved [read-only collector task](tasks/object-graph-gc-readonly-20261109.md)
addresses the shared runtime allocation found by the matched DI/manual benchmark.
Its candidate requires rebuilt source-object consumers and exact SDK qualification;
do not infer a publication or default change from local proof.
