# Native typed PipeView XML

PipeView has two explicitly selected authoring formats: `.pview` for declarative
views and `.pxml` for XML. Ordinary PipeLang models remain `.pipe`. Generic XML
files remain `.xml`; `.vpipe` is not a PipeView extension. The file-owning SDK
boundary selects the syntax. The byte-oriented `pipelang.native-model-view.v1`
request accepts `source_format: "pview"` or `source_format: "pxml"`; omission
preserves the existing declarative protocol behavior. It never guesses syntax
from the content. Neither format adds views to ordinary `.pipe` model discovery.

The native XML frontend projects checked syntax tokens, with authored XML byte
ranges, into the existing typed view and style checker. Both formats use the
same `View`/`Node` model, manifest validation, adapter emitter, style resolver and
optional style descriptor. There is no XML runtime, alternate schema, renderer,
Qt dependency or interpreter. Typed action return values, async execution and
cancellation metadata retain the shared checker and generated adapter contracts.

## Document contract

```xml
<View name="SettingsView" model="SettingsModel"
      profile="pipelang.native-model-view.v1" style="Theme">
    <Style name="Theme">
        <Token name="inset" type="length" value="16px"/>
        <Property name="padding" value="inset"/>
        <Property name="text" value="#EAF1F8FF"/>
    </Style>
    <Column id="root">
        <TextField id="name" value="{bind model.draft.playerName}"
                   changed="{model.Rename}" sensitive="true"/>
        <Button id="save" label="Save" enabled="{bind model.CanSave()}"
                clicked="{model.Save}"/>
    </Column>
</View>
```

`View` requires `name`, `model` and the exact native `profile`. An optional local
`style` and an imported pair of `light` and `dark` palettes are mutually
exclusive. See [shared stylesheets](pipeview-styles.md#shared-stylesheets) for external `.pstyle` sources and library forwarding. Place imports first, then local styles, then one control root. The external
model is supplied by the ordinary-model manifest. Model fields and pure scalar
getters use `{bind model.member}` and `{bind model.Getter()}`; events reference
typed methods as `{model.Method}`. Application state and logic stay in that model.

The supported controls are `Column`, `Row`, `Label`, `Button`, `Toggle`,
`TextField` and `PercentStepper`. Attributes correspond to the same declarative
properties: `id`, `text`/`label`, `value`, `enabled`, `sensitive`, `width`, `height`,
`changed` and `clicked`. The shared checker enforces which properties and event
types apply to each control. Booleans use `true`/`false`; dimensions use decimal
integers. Literal text and IDs are XML attribute strings, never source fragments.
Only layout controls contain children; leaf controls may be self-closing or have
an empty paired closing tag. Child order is preserved. Unknown or inactive
attributes, extra roots, text children and unknown controls fail explicitly.

`Style` requires `name` and optionally `extends`. Its children are
`Token name="..." type="length|color" value="..."` and
`Property name="..." value="..."`; both optionally accept `override="true|false"`.
Values are logical pixel lengths, `#RRGGBBAA` colors or token names. XML style
members use the existing declaration, inheritance, type, range, cycle and override
rules, including validation of unselected styles. A `Theme.pxml` test fragment
contains style elements for insertion inside `View`; it is not a standalone view.

## Packaged forms and conversion

[Settings.pxml](../../examples/pipeview-settings/Settings.pxml) and
[Settings.pview](../../examples/pipeview-settings/Settings.pview) are equivalent
authoring choices for the same Settings.pipe model. Both are ahead-of-time
inputs. Changes to either frontend must keep the same checked bindings,
actions, style resolution and emitted behavior for each supported backend.

An XML import such as `<Use alias="Kit" from="PipeKit.Controls/Forms/Controls.pview"/>`
selects the same verified package asset as a declarative import. Supply both
`light="Kit.FilamentLight"` and `dark="Kit.FilamentDark"` on View. A
qualified leaf such as `<Kit.Action id="save" caption="Save" invoke="{model.Save}"/>`
uses the package's parameter names. Use `{bind model.Name}` for a binding
and `{model.SetName}` for a method. Double an initial literal opening brace
in a component argument. The shared checker resolves the primitive,
parameter types and actions. Imports never read files outside the supplied
package map. Component libraries can use either .pview or .pxml.

### Nested form layout

Native, Qt and HTML accept a nonempty Row or Column at the root or as a
child of either container. Rows split available width equally and align
children at the top. Columns stack children and place the next group below
the tallest branch of a Row. Tab order follows the authored leaves in
depth-first order. IDs are unique across the form, so links and status
references can cross group boundaries.

The shared form profile uses the parser's 128-node budget for containers
and leaves combined, with at most eight levels. A primitive TextField takes its label
from the previous sibling in the same Column. A packaged Field carries
its caption and can go directly inside a Row. Form controls use automatic
sizes. Explicit dimensions, empty groups and row splits leaving less than
64 pixels per control at the 540-pixel desktop width fail compilation.

Native uses a 72-pixel line, 32-pixel side margins and 16-pixel horizontal
gaps. The same generated bounds drive Cairo clipping and pointer input.
Qt uses box layouts. HTML uses nested CSS grids with native form controls,
so text can wrap and the browser can size each group without scripting.
Include the generated adapter's `Layout()` CSS in the page stylesheet.

Rows stack together in source order below 384 pixels of form content
width. The compiler raises this threshold for denser layouts to preserve
a minimum 64-pixel leaf width with 16-pixel gaps. Desktop windows include
64 additional pixels of side margins. Widening the form restores its
original groups. Reflow preserves editor instances, draft and focus.
The settings example occupies seven desktop lines wide and nine stacked.

### Authoring a component library

A library uses the same style elements as a view. Put styles before the
component declarations. For example, a field with an editable text binding
and a fixed length limit can be declared as follows.

```xml
<Library profile="pipelang.native-model-view.v1">
    <Component name="Field" kind="TextField" label="caption"
               value="text" changed="edit" maxLength="40"/>
</Library>
```

Each attribute after name and kind maps a primitive property to a public
parameter. The exceptions are the fixed boolean secondary and integer
maxLength properties. Text fields accept a maxLength of 1 to 128 UTF-16
code units, matching HTML and Qt. A supplementary character uses two units.
Native Backspace removes one Unicode scalar at a time.
The shared component checker validates the primitive,
required parameters and limits. Select the exact package path, including
its extension. Neither parser searches for a sibling with another suffix.

To convert a standalone component library, send the following request to
`pipelang-model-viewc`. Use the opposite source and target formats for
the reverse direction. No application model is needed.

```json
{
    "protocol": "pipelang.native-model-view.v1",
    "source_kind": "library",
    "source_format": "pview",
    "convert_to": "pxml",
    "source": "component Action : Button(label: caption, clicked: invoke);"
}
```

The compiler checks the declarations and reparses the converted library.
It returns `converted_source` only if every projected token retains its
kind and value. View conversion keeps import paths intact, so converting
a library separately requires updating imports to its new signed path.

### Converting a view

For source conversion, add `"convert_to": "pxml"` to a declarative
`pipelang.native-model-view.v1` request or `"convert_to": "pview"` to an
XML request. Use the same model manifest, backend and verified components.
The response adds `converted_source` only after the other frontend
reproduces the selected compiler outputs. The 64 KiB output limit and
destination grammar apply. This preserves typed behavior and normalizes
formatting. Comments and original whitespace are discarded. The compiler
does not modify the input file.

Packaged forms support Native, Qt Widgets and zero-JavaScript HTML. The ForgePipe
profile retains its existing primitive views. The Qt form resolver is separate
from the QObject model bindings. The settings package rehearsal compares
the generated adapters, manifests and HTML PipeLang sources and tests
conversions and refusals. Add paired cases when extending either syntax.

## XML admission and diagnostics

The document is UTF-8 XML 1.0. An initial UTF-8 BOM and XML declaration are
optional. The declaration supports version `1.0`, optional UTF-8 encoding and
optional `standalone="yes|no"`. Both quote styles and comments are supported.
Attribute whitespace follows XML normalization: literal CR/LF/tab become spaces,
while numeric character references preserve their represented characters.
The five predefined entities and decimal/hexadecimal character references are
supported. Malformed UTF-8, invalid XML scalars, duplicate attributes, unclosed or
mismatched tags and invalid references fail without repair or replacement.

This is a bounded typed dialect, not a general XML document processor. Names are
unqualified ASCII names. Namespaces, DTDs, entity declarations, external resources,
CDATA, processing instructions and content text are unsupported. No file, network
or entity expansion operation occurs. The source limit is 65,536 bytes. The shared
view limits remain 128 controls and depth 8. XML admits at most 16 attributes per
element, 32 styles, 128 members per style and 16,384 projected tokens; the shared
style checker additionally retains its token, inheritance and resolution limits.

XML syntax diagnostics use `PMV3001`; typed view diagnostics retain `PMV1001` and
style diagnostics retain `PMV2001`. Ranges refer to original UTF-8 XML byte
offsets, generally the offending attribute or opening tag. JSON/format/manifest
admission errors retain `PMV0001`. There is no canonical-source offset masquerading
as an authored XML location.

## Historical profiles and qualification

The retained `SettingsView.xml` and frozen legacy-settings fixtures describe the
historical `pipelang.pipeview.source.v2` runtime with inline `State` and
`Action`/set/save/revert declarations. Their filenames and bytes remain historical
evidence. The native XML frontend explicitly refuses that profile and those
declarations; renaming an old file does not convert its runtime semantics.

The active `examples/settings/SettingsView.pxml` instead matches the active
`SettingsView.pview`, including its existing `SettingsModel` methods and styles.
The native process oracle compares exact generated headers, view manifests and
style descriptors for both syntaxes, escaping, dimensions, enabled state and
the active settings example. XML refusal cases exercise shared type failures,
authored spans, syntax safety and capacity limits. Exact generated adapter parity
covers the transport implementation; installed runtime, sanitizer, platform and
interactive qualification remain separate checks. A staged implementation alone
does not establish any of those acceptance claims.


Local Linux/amd64 qualification completed on 2026-11-03. The declared native
build, check, default test and offline package/relocation workflows passed. The
389-case native model/view oracle passed normally and with the XML frontend
instrumented with ASan/UBSan. All six Settings runtime/inspection tests passed
for both source formats normally and under sanitizers; both affected Forge
native examples also passed in both modes. The installed engine implementation
was not newly sanitizer-qualified. Forge example configuration retains its
existing Python discovery dependency; selected native C++ tests execute.

The qualified SDK manifest is
`aeaa856d403db28f3a1f56e9fdd97464212daf6696d865ed37a934fc600bc57a`.
Local receipts, archive identity and scope limits are recorded in
`/tmp/engine-domain-boundaries-20261101/PIPEVIEW-NATIVE-FORMATS-QUALIFICATION-20261103.md`.
Resource limits and serial builds were preserved. Interactive UI, Windows/macOS,
hosted delivery and publication remain unqualified; release pins and live SDK
selections were not changed.
