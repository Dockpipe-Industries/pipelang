# PipeLang

## Portability freeze and permanent acceptance rule

Freeze new features until the portability stack tracked by #362 has landed.
Keep changes focused on closing the recorded gaps, conformance and qualification.
Do not count a story as complete from a green build or a cross-link alone.

Every portable capability must have the same observable contract and native
tests on Linux, macOS and Windows, each on x64 and ARM64. Register every new
selectable model fixture in workflows/test/assets/scripts/portable-fixtures.txt
and exercise it in both runner families. For other suites include positive,
failure and cancellation cases where applicable in each native campaign.
Use OS-specific implementations where needed. Test the common outcome on all
six hosts and separately verify hardware or OS-specific details where present.

Missing native coverage, silent skips and reduced test selections block
qualification. Keep optional provider receipts separate from core results.
Record the revision, native architecture, SDK identity and executed cases.
Preserve existing resource ceilings and approved runner trust boundaries.

## Cross-platform support

PipeLang is a cross-platform language. Deliver language, compiler, runtime,
SDK, package and CLI features on Linux, macOS and Windows across the supported
architectures. Keep the public contract, diagnostics and safeguards consistent.
Use the existing portable APIs and isolate necessary OS differences in the
owning platform implementation. A missing host capability belongs in the
language or SDK backlog and implementation. Do not turn it into a Linux-only
product requirement or ask consumers to work around it.

Exercise the same behavior on each supported host through the repository's
DockPipe workflows and CI matrix. For installed tools, test the relocated SDK.
Report the hosts and architectures actually verified, and identify any gaps
before claiming parity. A passing run on one host covers only that host.

## Required direction: PipeLang engine first

The user reaffirmed on 2026-11-05 that ForgePipe itself must be authored in
PipeLang, alongside the game. Engine first means developing PipeLang until it
can implement the engine, then qualifying those engine capabilities before
adapting MesaMoto. A C++ engine exposed through PipeLang bindings does not meet
this requirement. Native execution and Qt independence do not establish
PipeLang implementation.

When an engine capability is missing from PipeLang, implement and qualify a
coherent general language/compiler/runtime capability in PipeLang's repository,
then implement the engine responsibility in PipeLang in ForgePipe. This applies
to rendering, platform integration, input, UI, audio, physics, geometry, resource
lifetime and scheduling. Do not declare these responsibilities permanently C++
or assume a handwritten native adapter is necessary. External API access must
be supported through language-owned interoperability rather than a replacement
C++ engine implementation. Generated C++ is a compiler artifact, distinct from
handwritten production engine code.

MesaMoto is the proving-ground consumer, not the architectural lead. Preserve
existing source, behavior witnesses, resource limits and assertions as migration
evidence. Current mixed C++/PipeLang qualification is a baseline, not completion
of this objective. Do not resume game feature expansion or repeated qualification
of the mixed architecture as a substitute for language and engine migration.
This correction records direction; it does not authorize deleting existing work,
changing SDK pins, launching processes, committing or releasing.

This repository owns the PipeLang compiler, SDKs, command line tools and language
conformance fixtures. It imports no DockPipe implementation source. Consumers use the installed,
versioned native compiler and SDK.

This repository must contain zero Go/Python source, scripts, manifests and
toolchain dependencies. Use C++ for native compiler, runtime and platform
integration. Run development operations through DockPipe. Unused historical
language profiles, Go APIs and research harnesses may be removed; do not recreate
them solely because they exist. Preserve inherited uncommitted work in a verified
snapshot outside the checkout before retirement. Workflow-specific scripts belong
beside their workflow in `workflows/<name>/assets/scripts`.

New explicitly selected ordinary-model semantics live in
`src/native/model-compiler`; typed native view compilation lives in
`src/native/model-view-compiler`. The owned-value/task runtime and exact installed
SDK belong to `sdk/pipeview/model`. Keep headless model/runtime consumers free of
ForgePipe/Qt dependencies; host-specific generated view bridges remain optional.
Preserve frozen regression inputs; retired historical profiles are not executable support promises.

Use `DOCKPIPE_BIN=/absolute/path/to/dockpipe` and invoke `workflows/check`,
`workflows/build` and `workflows/test` through explicit `--workflow-file` paths.
These run repository hygiene and bounded baseline checks. The default workflows use the independently qualified C++ `pipelang-contained` job/unit runner;
use it through the declared workflows as documented in validation guidance.
Keep compiler tests and resource campaigns within the unchanged verified caps.
The old harness is retirement input, not a permanent dependency; do not
add Go or Python build/test/packaging implementations. Never claim full-suite
coverage from a selected native subset. Preserve frozen compatibility goldens.

PipeLang's direction is a modern object-oriented language with familiar C#/Java
readability and expressiveness for humans and AI. Read the language direction in
`docs/agents/backlog.md` before designing consumer-driven capabilities. Mature C#
features are design references, not a requirement to clone every feature. When a
missing feature would materially worsen real consumer code, implement a coherent,
broadly useful capability instead of accumulating special cases, duplication,
manual unrolling or awkward helpers. Bounded slices are verification steps, not
the destination or an excuse for poor application architecture.

Implement new compiler/runtime capabilities in C++ first; avoid new Go
implementations that merely create future porting work. Retired Go code is not a build or correctness dependency. Make shared
semantic/IR changes deliberately and prove behavior independently. Preserve compatibility, resource limits and explicit
selection contracts, and label planned support separately from implemented support.
AI-first means clear semantics, strong types, explicit effects/failures, useful
diagnostics and inspectable behavior while preserving readable application code.
As async/parallel needs arise, define task ownership, cancellation, failure
propagation, cleanup, bounded concurrency and result ordering coherently.

Use descriptive names, ordinary formatting, clear failure propagation and bounded
resources. Do not introduce engine implementation code or sibling checkout paths.

Author shared PipeView presentation in verified .pstyle files. Reuse named
tokens, base styles and explicit overrides in .pview and .pxml. Keep browser
rules in the HTML section and emit platform code through the owning renderer.
Do not duplicate shared palettes or hand-assemble styles in application code.
Verify matching generated output and accessible focus before changing defaults.

Preserve blank lines between logical sections. Do not compress or remove spacing that aids readability.

Route tasks through `docs/agents/index.yaml`. Read focused architecture,
validation and workflow guidance as needed. `docs/agents/backlog.md` records the
gradual C++ migration direction and outstanding publication/qualification work.

## Self-hosted SDK tools

Write tool behavior in PipeLang whenever the language can express it. This
includes argument validation, package policy, signing, publication and recovery.
Keep reusable APIs in the owning SDK library and put the executable entry point
in a thin PipeLang tool. Limit C++ integration to compiler and platform needs
such as launching the installed tool and holding OS locks. Extend a general
language capability when needed instead of creating a second implementation
in shell, C++, or a consumer workflow.

Ship the library with its SDK version and verify its source inventory through
the SDK manifest. Build the CLI from that same library. A clean install must
bootstrap offline without fetching itself. Test a relocated SDK with DockPipe
absent, including a library consumer, successful operations, rejected tampering
and failure paths. DockPipe orchestrates the installed commands and supplies
runtime credentials. Keep operator keys outside SDKs, fixtures and logs.

Keep registry policy in `PipeLang.Packages`. Before adding any build input,
trace its dependencies through CI preparation and the default SDK install.
Reject any path back through DockPipe artifacts, a previous SDK, PipeServe,
S3 or another SDK consumer, including prefilled caches and staged bundles.
Keep workflow orchestration outside the product. Require a clean disconnected
build and a relocated full-client test before review. Never ship a fixture or
bootstrap-only transport. Preserve the isolated `workflows/packages` checks.
See [SDK independence and regression criteria](docs/agents/tasks/sdk-bootstrap-independence-20261221.md).

Use the versioned SDK contract for compatibility and its package tooling to
produce descriptors, lockfiles and integrity hashes. Never hand-maintain a
second checksum list in a consumer. Include a reproducible regeneration command
and a check that fails on drift. If native code is needed for an operation,
document the missing language capability and keep the exception narrow.

## Dependent pull or merge requests

Use the curated `dorkpipe-pr-stacks` skill to verify the chain, number its layers,
and show the final landing branch. If the skill is unavailable locally, read the
[pinned DorkPipe skill source](https://github.com/Dockpipe-Industries/dorkpipe/tree/67efed78ef0daf09a79490d6a5128b757d568257/packages/dorkpipe/resolvers/dorkpipe/assets/skills/dorkpipe-pr-stacks).

## One type per file

Declare each class, struct, record, enum, interface and other named type in
its own file. This includes small helper types and types used only in tests.

## Parameter wrapping and method documentation

- When a method or function declaration wraps, keep the first parameter on the
  declaration line. Put each remaining parameter on its own line, indented one
  level from the declaration. Follow language syntax and any required formatter.
- Use language-native documentation comments for public methods and functions,
  such as `///` XML comments in C#. Document private helpers the same way when
  callers need to know about a deadline, a side effect, or a failure condition.
  Describe the contract and meaningful parameters, results, cancellation, and
  failure behavior where they affect callers.

## Structured data and JSON

Apply this rule to authored code, tests, fixtures, and build tooling.

- Use typed request, response, and configuration models for structured data.
  Serialize and parse them through the language's standard library or the
  repository's existing codecs.
- In PipeLang, use `json(...) Record` and the generated codecs for stable
  schemas. Use `JsonNode` for genuinely dynamic payloads and the SDK JSON
  writer for dynamic structures.
- Use serializers or codecs to produce JSON. Compare decoded values when
  testing JSON semantics. Never assemble JSON through string concatenation,
  interpolation, or handwritten escaping outside intentional raw test fixtures.
- Tests may author or generate raw JSON for independent parser inputs,
  including valid representations and malformed input. Use independent raw
  expected-output fixtures when testing a writer's exact bytes or protocol
  framing. Fixtures may concatenate or repeat bytes to exercise exact size or
  streaming limits. Document the property under test and the exact byte or
  element count when the test depends on it.

## External Code Reviews

- Always create pull requests in draft mode.
- Never mark a pull request as ready for review.
- Never trigger CodeRabbit reviews or re-reviews.
- Address existing CodeRabbit findings when instructed.
- Only a human may authorize an external review.

## PipeLang ports and publication

When porting a workflow, compare its invariants with other consumers first.
Put reusable behavior in the owning PipeLang SDK library. Keep product formats,
release ordering and provider-specific arguments in the consumer's PipeLang
source. Limit host adapters to platform I/O, credential isolation and existing
wire encodings. Never keep a second policy implementation as a fallback.

Consume an explicit, versioned SDK artifact. Generate integrity data from the
build and verify it before use. Compare old and new plans, including headers,
signature sidecars, dry runs and failure paths. A failed payload receipt or
a change to any metadata file must block every metadata write. Test the
installed artifact outside the source checkout before retiring the old path.

## String interpolation

Prefer [checked string interpolation](docs/concepts/pipelang-direct-native.md#checked-string-interpolation)
for readable PipeLang messages with several values, such as
`"Loaded ${count} files from ${directory}"`. Keep structured writers for
serialized data and bounded builders for repeated appends. Escape literal
`${` as `\${` when emitting PipeLang source.

## Native CI targets

Use the landing branch for native CI, including upper GitHub stack layers and
merge groups. Keep dev at five targets (Linux and Windows x64 and ARM64,
macOS ARM64). Require native Intel macOS too for staging, master and full
manual qualification. Preserve the independent nightly Intel regression.
Keep producer, provider, archive and aggregate checks aligned with the
selected targets. Only dev pushes may publish the five-target dev SDK.
See [native validation](docs/agents/core/validation.md).

## Typed domain values

When a property, parameter or result has a closed set of valid values, model
that set in its type. Use an enum, tagged union or validated value object.
A string or integer plus named constants still admits invalid values. Name
quantities and limits with typed constants and units.

Define each concept once at the lowest layer that owns its meaning and
serves its consumers. Look for the existing platform, SDK or package type
before adding another. Keep application choices out of the language core.
Distinguish a requested policy from its resolved state.

Parse external spellings and numeric codes at the configuration, CLI, JSON,
storage or ABI boundary. Preserve the wire format, reject unknown values
deliberately and handle typed cases exhaustively. Keep extensible identifiers
open. Test round trips, unknown input and cancellation where applicable.
Apply this rule to authored source, tests, examples and generators. Review
ownership and semantics even when automated checks pass.
