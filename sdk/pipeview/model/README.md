# Experimental native ordinary-model SDK

PipeLangModel 0.1.0 is the C++20 SDK for ordinary typed models and compiled
views. The default root workflows build, test and package it. Unused historical
Go/Core/source-v1/v2 implementations have been retired.

## Live view and logic replacement

Design requirement for [PV-07 and PV-08](https://github.com/Dockpipe-Industries/pipelang/issues/59).
Static binding and inspection do not establish live replacement. Use the
[language contract](../../../docs/concepts/pipelang-foundation-contracts.md#live-script-replacement)
for every affected owner, including action logic. A view edit cannot bypass
a protected model or silently rebuild a protected subtree.

Prepare style, structure, bindings, catalog and action changes together.
Validate stable control identities, types, event signatures, subscriptions
and ownership before commit. At a UI safe point between dispatch and layout,
publish one compatible generation. Retain model identity, unsaved values,
selection, focus, scroll anchor and pending actions. For a removed control
use a declared surviving focus target and release its subscriptions once.
Ignore stale completions. Preserve the last good tree on rejected edits,
failed binding, cancellation or restart-required decisions. Report the
affected owner and recovery action. Scoped recreation requires explicit
support. Keep the editor and reload service optional in shipped builds.

### Installed interaction cases

- Edit a field, focus it and scroll. Change spacing and insert a sibling.
  Assert the same draft, focus, scroll anchor and one active subscription.
  Replace compatible action logic. The next click must execute it once.
- Change a bound type incompatibly, then edit an opted-out action through
  its parent. Require a restart reason for each and verify the old action
  remains callable with no disposal or state change.
- Reject malformed markup and a failed staged binding. Retry a valid edit,
  complete an earlier request and assert one publication and no stale write.
  Measure rebuild and publication latency independently.

## Localized text and accessible names

[PipeView story 27](https://github.com/Dockpipe-Industries/pipelang/issues/27)
tracks this design. Bind visible and accessible text by stable message ID
and typed arguments. Check argument names and kinds in versioned packaged
catalogs. Select region, language and configured default in order. Diagnose
a missing key and retain a visible deterministic fallback. Use locale data
for plural selection and number and date formatting. Never parse displayed
text for application decisions. Keep diagnostic strings and ABI stable.

Refresh affected bindings as a snapshot on language or argument changes.
Prepare catalogs outside rendering. Avoid lookup and formatting on unchanged
frames. Reject invalid replacements atomically. Test a relocated consumer
with two languages, regional fallback, missing IDs, singular and plural,
Unicode, text expansion and right-to-left mixed content. Verify focus,
layout and screen-reader output separately from headless text assertions.

## Native model projects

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
wrap a model manifest in a QObject.

For [settings forms](../../../examples/pipeview-settings/README.md),
select `--view-backend qt` to generate a Qt 6 Widgets adapter. Construct
the adapter with a model reference that outlives it and an optional parent.
Use `refresh()` after external model edits and `setDark(bool)` for Filament.
For a standalone Linux x64 window use `pipelang_add_desktop_form` with
`BACKEND qt` or `BACKEND native` and the same MODEL, VIEW, NAMESPACE and
CACHE arguments. Only Qt selection discovers Qt Widgets and D-Bus.
Qt forms use nested QHBoxLayout and QVBoxLayout groups. The root must be
a Row or Column. A standalone Button remains outside the Qt form profile.

For a single native button, compiling the generated ModelView.hpp once with
`PIPELANG_NATIVE_BUTTON_MAIN` supplies an entry point and the C ABI in
`pipelang/pipeview/button.h`. The generated code owns the model and lends the
button to `pipelang_button_run` on the owner thread. A PipeLang host can copy
the label and arguments, project colors and geometry, hit-test, set focus and
dispatch the resolved action. The button handle expires when the host returns.

The Linux x64 example uses checked binary64 addition, subtraction and
multiplication in C interop. Nonfinite results fail the entry. A scoped
acquisition may take a non-null secondary handle directly from a lookup on
its first owner, as in the Xlib visual used to create a Cairo surface. The
lookup's remaining arguments and the acquisition's other arguments must be
scalars. The secondary handle cannot be saved as a local.

For HTML, compile the separate generated ModelView.hpp once with
`PIPELANG_HTML_BUTTON_MAIN`. The same owner-thread entry contract supplies
a fresh model per invocation. The host uses `pipelang/pipeview/form.h` to read
arguments, submit the exact ID suffix of a form field and copy the escaped
button markup. For each public `int` field, the compiler emits a
`PipeViewInteger_<field>` function that copies its current decimal value
into a caller-owned buffer. The example's Html.h declares the one symbol
it uses. The Linux x64 PipeLang host writes a complete page to stdout.
HTTP transport remains the caller's responsibility.

HTML resolution also produces `ModelView.pipe` and records its digest in
`bindings.json`. To render in an ordinary PipeLang application, include
that file and the original model in the project. Name the model file after
the model class so its implicit module matches the generated import.
Import `PipeView.Generated.<view>` and call `<view>Adapter.Html(instance)`
for the escaped control. `Submit(instance, body)` accepts the complete
form as a ByteBuffer. It compares the exact field and checks availability
before dispatch. Unknown or disabled actions return success with false.
Action cancellation and failure propagate through the result. The
[PipeServe example](../../../examples/pipeview-button/serve/README.md)
compiles both sources into one listener.

## Native form executable on Linux x64

The installed package exposes an opt-in Linux Cairo form host. Only targets
using this helper need the X11, GIO and Cairo development files and pkg-config.
With SDL2 2.26 or newer available through pkg-config, the helper also
builds the Wayland loop. Set PIPEVIEW_WAYLAND to OFF for X11 alone.
With both transports built, a nonempty WAYLAND_DISPLAY or WAYLAND_SOCKET
selects Wayland. A failed Wayland initialization returns an error.
Otherwise Xlib handles the window. The Wayland loop uses a resizable
SDL window. A small C inline helper checks the borrowed framebuffer's
pixel layout and exposes it to Cairo for one paint. Both loops use the
same PipeLang control behavior and Cairo drawing. The compiler generates
the adapter and model dispatch.

```cmake
find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
pipelang_add_native_form(profile
    MODEL Settings.pipe VIEW Settings.pview
    NAMESPACE settings_app CACHE "${PIPEKIT_CACHE}")
```

Supply the project manifest and lock in the current source directory and
an absolute path to the restored cache. Each target gets its own build
directory. Binding generation verifies cached sources offline on every
build. The first static label supplies the window title when it is the
first row. Otherwise the title is PipeView.

PipeView owns the [responsive layout](../../../docs/concepts/pipeview-native-xml.md#nested-form-layout),
Cairo drawing, keyboard and pointer
handling, focus and activation. PipeKit supplies component declarations and
selects control variants. The application supplies the view and typed model.
See the [installed consumer](../../../examples/pipeview-settings) for input
tests, package setup and the separate HTML backend.

### Short form windows

The Native host keeps the viewport height and vertical offset in
`FormState`. It scrolls one line per wheel event. Focus traversal, links
and window resizes bring the focused row into view. Scrolling or resizing
cancels a pending press. A pointer release uses the same offset as drawing
before revealing its target. Resizing preserves the requested height,
including when rows stack.

The Qt adapter is a QScrollArea. It lets Qt handle wheel and scrollbar
input and reveals focused child widgets, including space for an editor
caption. Neither host rebuilds the model or the control tree when scrolling.
The HTML renderer relies on browser focus navigation and document scrolling.

### Shared form colors

A component package can declare named styles before its components.
Select both styles on a form with
`view Profile(model: Settings) theme(light: Kit.Day, dark: Kit.Night)`.
Each imported style must resolve exactly six opaque #RRGGBBAA colors.
Inheritance and token references use the existing PipeView style rules.

| Property | Use |
| --- | --- |
| background | Window and primary action text |
| text | Labels and editor text |
| focus | Keyboard focus, links, checkmarks and primary actions |
| control | Secondary actions |
| field | Editor surface |
| border | Editor edge |

Native compiles the styles into constant palettes. X11 waits in GLib for input and theme changes. Wayland processes GLib
notifications between SDL events with a 50 ms maximum event wait in
automatic mode. Both receive notifications from the [XDG Settings portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Settings.html)
and GSettings. With no argument or `--theme=system`, PipeView reads
`org.freedesktop.appearance` through ReadAll and follows SettingChanged.
The initial read has a 350 ms timeout. A replacement service triggers an
asynchronous refresh. An intervening signal supersedes a pending reply.

The portal values 1 and 2 select dark and light respectively. With no
preference, an unknown value or a missing provider, PipeView consults
`org.gnome.desktop.interface color-scheme`. Only `prefer-dark` selects dark.
Missing schemas and keys fall back to light. The explicit `--theme=light`
and `--theme=dark` options bypass both providers.

The generated HTML adapter's
`Palette()` supplies a CSS root rule with variables such as
`--light-background` and `--dark-background`. Include it before the
component stylesheet so the browser can switch modes without a script.
