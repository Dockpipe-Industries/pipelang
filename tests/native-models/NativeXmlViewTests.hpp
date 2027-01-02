// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "../../src/native/support/support.hpp"
#include <string>
#include <utility>
#include <vector>

namespace pipelang::tests {

// Uses the existing process oracle and installed compiler, not a second checker.
template <typename Oracle>
void nativeXmlViewTests(Oracle &oracle, const tools::Json &declarativeRequest,
                        const tools::Json &declarativeResponse)
{
    using tools::Json;
    using tools::require;
    const auto replace = [](std::string source, const std::string &before, const std::string &after) {
        const auto position = source.find(before);
        require(position != std::string::npos, "XML test mutation did not match: " + before);
        source.replace(position, before.size(), after);
        return source;
    };
    Json library{{"protocol", "pipelang.native-model-view.v1"}, {"source_kind", "library"},
                 {"source_format", "pview"}, {"convert_to", "pxml"},
                 {"source", "styles from \"Fixture.Controls/Forms/Palette.pstyle\";\n"
                            "component Field : TextField(label: title, value: text, changed: edit, maxLength: 40);"}};
    const auto convertedLibrary = oracle.invoke(library, true);
    require(convertedLibrary.at("ok") == true, "component XML conversion failed");
    const auto xmlLibrary = convertedLibrary.at("converted_source").template get<std::string>();
    require(xmlLibrary.find("<Styles from=\"Fixture.Controls/Forms/Palette.pstyle\"/>") != std::string::npos,
            "converted library lost its forwarded sheet");
    library["source_format"] = "pxml";
    library["convert_to"] = "pview";
    library["source"] = xmlLibrary;
    const auto restoredLibrary = oracle.invoke(library, true);
    require(restoredLibrary.at("ok") == true, "component declarative conversion failed");
    library["source_format"] = "pview";
    library["convert_to"] = "pxml";
    library["source"] = restoredLibrary.at("converted_source");
    require(oracle.invoke(library, true) == convertedLibrary, "component round trip changed the declaration");

    library["source_format"] = "pxml";
    library["convert_to"] = "pview";
    for (const auto *invalid : {"maxLength=\"129\"", "maxLength=\"-1\"", "unknown=\"text\"", "label=\"again\""}) {
        library["source"] = replace(xmlLibrary, "maxLength=\"40\"", invalid);
        const auto rejected = oracle.invoke(library, true);
        require(rejected.at("ok") == false && !rejected.contains("converted_source"),
            "invalid XML component returned converted source");
    }

    const auto source = oracle.source("tests/native-model-views/Fixture.pxml");
    auto xml = declarativeRequest;
    xml["source_format"] = "pxml";
    xml["source"] = source;
    const auto plain = oracle.admitted("XmlView", xml, true);
    require(plain == declarativeResponse,
        "XML changed typed adapter bytes, action/cancellation transport or view identity");

    auto explicitDeclarative = declarativeRequest;
    explicitDeclarative["source_format"] = "pview";
    require(oracle.admitted("ExplicitDeclarativeView", explicitDeclarative, true) == plain,
        "explicit pview format changed legacy protocol behavior");

    auto styledXml = xml;
    styledXml["source"] = replace(replace(source, "profile=", "style=\"Compact\" profile="),
        "    <Column", oracle.source("tests/native-model-views/Theme.pxml") + "    <Column");
    styledXml["style_inspection"] = "pipelang.native-style-descriptor.v1";
    auto styledDeclarative = declarativeRequest;
    styledDeclarative["source"] = oracle.source("tests/native-model-views/Theme.pview")
        + replace(declarativeRequest.at("source").template get<std::string>(),
                  "FixtureModel) {", "FixtureModel) style Compact {");
    styledDeclarative["style_inspection"] = "pipelang.native-style-descriptor.v1";
    const auto themed = oracle.admitted("XmlStyledView", styledXml, true);
    require(themed == oracle.admitted("XmlEquivalentDeclarativeStyle", styledDeclarative, true),
        "XML style inheritance, overrides or descriptor differ from declarative styles");

    const auto convert = [&](Json request, const std::string &target, const Json &expected) {
        request["convert_to"] = target;
        const auto converted = oracle.invoke(request, true);
        require(converted.at("ok") == true && converted.contains("converted_source"),
            "typed view conversion failed: " + converted.dump());
        request.erase("convert_to");
        request["source_format"] = target;
        request["source"] = converted.at("converted_source");
        require(oracle.invoke(request, true) == expected, "conversion changed typed outputs: " + target);
    };
    convert(styledXml, "pview", themed);
    convert(styledDeclarative, "pxml", themed);

    // Both surface grammars select the same external, inherited native style.
    auto external = styledDeclarative;
    const auto sheet = oracle.source("tests/native-model-views/Theme.pview");
    external["components"] = {{"./Theme.pstyle", sheet}};
    external["source_format"] = "pview";
    external["source"] = std::string("use Skin from \"./Theme.pstyle\";\n") +
        replace(declarativeRequest.at("source").template get<std::string>(),
                "FixtureModel) {", "FixtureModel) style Skin.Compact {");
    auto externalXml = external;
    externalXml["source_format"] = "pxml";
    externalXml["source"] = replace(replace(source, "profile=", "style=\"Skin.Compact\" profile="),
        "    <Column", "    <Use alias=\"Skin\" from=\"./Theme.pstyle\"/>\n    <Column");
    auto selected = themed;
    selected["style_descriptor"]["style"] = "Skin.Compact";
    require(oracle.invoke(external, true) == selected && oracle.invoke(externalXml, true) == selected,
            "external style changed the native adapter or inspection data");
    for (auto calculated : {external, externalXml}) {
        calculated["components"]["./Theme.pstyle"] = replace(sheet, "padding: inset;",
            "padding: min(32px, max(1px, subtract(add(inset, 2px), 2px)));");
        require(oracle.invoke(calculated, true) == selected,
                "length calculation lost the inherited token override");
    }
    convert(external, "pxml", selected);
    convert(externalXml, "pview", selected);
    for (auto request : {external, externalXml}) {
        request["convert_to"] = request.at("source_format") == "pxml" ? "pview" : "pxml";
        const auto reject = [&] {
            const auto response = oracle.invoke(request, true);
            require(!response.at("ok").template get<bool>() && !response.contains("header") &&
                    !response.contains("converted_source") && !response.contains("manifest"),
                    "invalid sheet published compiler output");
        };
        request["components"] = Json::object();
        reject();
        for (const auto &invalid : std::vector<std::string>{
                "", "style Other { gap: 1px; }", sheet + "component Bad : Label(value: text);",
                sheet + "style Bad { gap: subtract(2px, 4px); }",
                sheet + "style Bad { gap: add(4px, 64px); }",
                sheet + "style Bad { gap: min(2px, \"#ffffffff\"); }",
                sheet + "style Bad { gap: add(2px, missing); }",
                sheet + "style Bad { gap: max(2px, add(1px, 100px)); }",
                sheet + "style Bad { gap: 100px; }", sheet + "style Bad { text: 4px; }",
                sheet + "style A extends B {} style B extends A {}", sheet + sheet,
                sheet + "use B from \"./Other.pstyle\";", std::string(65537, ' ') + sheet}) {
            request["components"]["./Theme.pstyle"] = invalid;
            reject();
        }
    }

    const auto parity = [&](const std::string &id, const std::string &xmlSource,
                             const std::string &declarativeSource) {
        auto markup = xml;
        markup["source"] = xmlSource;
        auto text = declarativeRequest;
        text["source"] = declarativeSource;
        const auto expected = oracle.admitted("Xml" + id, markup, true);
        convert(markup, "pview", expected);
        convert(text, "pxml", expected);
        require(expected == oracle.admitted("Declarative" + id, text, true), "XML parity failed: " + id);
    };
    const auto declarativeSource = declarativeRequest.at("source").template get<std::string>();
    parity("Escaping", replace(source, "label=\"Save\"",
        "label=\"Caf&#233; &amp; &lt; &gt; &quot; &apos; &#x1F3CD;\""),
        replace(declarativeSource, "label: \"Save\"", "label: \"Café & < > \\\" ' 🏍\""));
    parity("Whitespace", replace(source, "label=\"Save\"", "label=\"A\r\nB\tC&#10;D\""),
        replace(declarativeSource, "label: \"Save\"", "label: \"A B C\\nD\""));
    parity("Dimensions", replace(source, "id=\"root\"", "id=\"root\" width=\"640\" height=\"480\""),
        replace(declarativeSource, "id: \"root\"", "id: \"root\", width: 640, height: 480"));
    parity("Disabled", replace(source, "enabled=\"{bind model.CanSave()}\"", "enabled=\"false\""),
        replace(declarativeSource, "enabled: bind model.CanSave()", "enabled: false"));
    parity("XmlDeclaration", "\xEF\xBB\xBF<?xml version='1.0' encoding='UTF-8'?>\n<!-- typed view -->\n" + source,
        declarativeSource);
    parity("PairedLeaf", replace(source, "<Label id=\"error\" value=\"{bind model.Error}\"/>",
        "<Label id=\"error\" value=\"{bind model.Error}\"><!-- empty --></Label>"), declarativeSource);

    const auto refusal = [&](const std::string &id, const std::string &candidate,
                              const std::string &message = "") {
        auto request = xml;
        request["source"] = candidate;
        oracle.refused("xml/" + id, request, true, message);
    };
    const auto mutation = [&](const std::string &id, const std::string &before,
                               const std::string &after, const std::string &message = "") {
        refusal(id, replace(source, before, after), message);
    };
    mutation("unknown-profile", "pipelang.native-model-view.v1", "pipelang.pipeview.source.v2", "historical State/Action");
    mutation("missing-model", " model=\"FixtureModel\"", "", "missing XML attribute: model");
    mutation("missing-profile", " profile=\"pipelang.native-model-view.v1\"", "", "missing XML attribute: profile");
    mutation("unknown-model", "model=\"FixtureModel\"", "model=\"Missing\"", "public model class");
    mutation("duplicate-attribute", "id=\"root\"", "id=\"root\" id=\"again\"", "duplicate XML attribute");
    mutation("attribute-separation", "name=\"FixtureView\" model=", "name=\"FixtureView\"model=", "whitespace separation");
    mutation("unknown-attribute", "id=\"root\"", "id=\"root\" mystery=\"1\"", "unknown XML attribute");
    mutation("invalid-boolean", "sensitive=\"true\"", "sensitive=\"yes\"", "Boolean attribute");
    mutation("negative-dimension", "id=\"root\"", "id=\"root\" width=\"-1\"", "nonnegative decimal");
    mutation("oversized-dimension", "id=\"root\"", "id=\"root\" width=\"8193\"", "dimension outside");
    mutation("identity-collision", "id=\"error\"", "id=\"name\"", "explicit and unique");
    mutation("unsafe-identifier", "name=\"FixtureView\"", "name=\"class\"", "unsafe code identifier");
    mutation("unknown-field", "model.Draft.Name", "model.Draft.Missing", "unknown public typed model field");
    mutation("wrong-binding-type", "model.Draft.Name", "model.Saving", "wrong scalar type");
    mutation("impure-getter", "model.CanSave()", "model.Fail()", "pure zero-argument scalar getter");
    mutation("unknown-method", "{model.Save}", "{model.Missing}", "public effect method");
    mutation("wrong-event-payload", "{model.Save}", "{model.SetName}", "no event payload");
    mutation("unbraced-reference", "{model.Save}", "model.Save", "require braces");
    mutation("attribute-injection", "{model.Save}", "{model.Save, label: &quot;Injected&quot;}", "trailing tokens");
    mutation("expression-injection", "{bind model.Draft.Name}", "{bind model.Draft.Name, sensitive: false}", "trailing tokens");
    mutation("state-declaration", "<Column id=\"root\">", "<State id=\"root\">", "historical XML State/Action");
    mutation("action-declaration", "<Column id=\"root\">", "<Action id=\"root\">", "historical XML State/Action");
    mutation("unknown-control", "<Column id=\"root\">", "<Grid id=\"root\">", "unsupported XML control");
    mutation("closing-tag", "</Row>", "</Column>", "mismatched XML closing tag");
    mutation("leaf-content", "<Label id=\"error\" value=\"{bind model.Error}\"/>",
        "<Label id=\"error\" value=\"{bind model.Error}\">ignored</Label>", "cannot contain text");
    mutation("multiple-roots", "</View>", "<Label id=\"extra\" text=\"No\"/></View>");
    mutation("namespace", "<View ", "<View xmlns=\"urn:pipeview\" ", "unknown XML attribute");
    mutation("raw-angle", "label=\"Save\"", "label=\"<Save\"", "raw '<'");
    mutation("unknown-entity", "label=\"Save\"", "label=\"&secret;\"", "unknown XML entity");
    mutation("null-reference", "label=\"Save\"", "label=\"&#0;\"", "invalid XML character reference");
    mutation("surrogate-reference", "label=\"Save\"", "label=\"&#xD800;\"", "invalid XML character reference");
    mutation("out-of-range-reference", "label=\"Save\"", "label=\"&#x110000;\"", "invalid XML character reference");
    refusal("dtd", "<!DOCTYPE View [<!ENTITY secret SYSTEM 'file:///tmp/private'>]>" + source, "DTDs");
    refusal("processing-instruction", "<?fetch url='https://example.invalid'?>" + source, "processing instructions");
    refusal("cdata", "<![CDATA[ignored]]>" + source, "CDATA");
    refusal("bad-comment", "<!-- invalid -- comment -->" + source, "malformed XML comment");
    refusal("trailing-content", source + "<Other/>", "after View");
    refusal("non-xml", declarativeSource);
    refusal("invalid-xml-character", std::string(1, '\0') + source, "invalid XML character");
    refusal("wrong-encoding", "<?xml version='1.0' encoding='UTF-16'?>" + source, "UTF-8 encoding");
    refusal("declaration-reference", "<?xml version='&#49;.0'?>" + source, "cannot contain character references");
    refusal("declaration-order", "<?xml version='1.0' standalone='yes' encoding='UTF-8'?>" + source,
        "encoding must precede standalone");
    refusal("source-size", std::string(65537, ' '), "invalid string member");

    // Every backend shares the same tree budget. A root Column leaves 127 slots.
    const auto formModel = oracle.admitted("WideFormModel", {
        {"protocol", "pipelang.native-model.v1"}, {"namespace", "pipelang_models"},
        {"source", "public Class WideForm { public int Hits = 0; public void Hit() { Hits = Hits + 1; } }"}});
    for (const std::string backend : {"native", "html", "qt"}) {
        auto form = declarativeRequest;
        form["model_manifest"] = formModel.at("manifest");
        form["backend"] = backend;
        std::string buttons;
        std::string tags;
        for (int count = 1; count <= 128; ++count) {
            const auto id = "item" + std::to_string(count);
            buttons += "Button(id: \"" + id + "\", label: \"Hit\", clicked: model.Hit);";
            tags += "<Button id=\"" + id + "\" label=\"Hit\" clicked=\"{model.Hit}\"/>";
            if (count != 16 && count != 17 && count != 25 && count != 127 && count != 128)
                continue;
            const auto name = "WideForm-" + backend + "-" + std::to_string(count);
            form["source_format"] = "pview";
            form["source"] = "view Large(model: WideForm) { Column(id: \"root\") {" + buttons + "} }";
            auto markup = form;
            markup["source_format"] = "pxml";
            markup["source"] = "<View name=\"Large\" model=\"WideForm\" profile=\"pipelang.native-model-view.v1\">"
                "<Column id=\"root\">" + tags + "</Column></View>";
            if (count == 128) {
                oracle.refused(name, form, true, "node or depth capacity");
                oracle.refused(name + "-xml", markup, true, "node or depth capacity");
            } else {
                const auto compiled = oracle.admitted(name, form, true);
                require(compiled == oracle.admitted(name + "-xml", markup, true),
                    "wide form output differs between PView and XML");
            }
        }
    }

    // A single imported form palette must supply both appearances. Exercise
    // the actual emitters so a successful syntax conversion alone cannot pass.
    const std::string palettePath = "Fixture.Controls/Forms/Palette.pstyle";
    const std::string controlsPath = "Fixture.Controls/Forms/Controls.pxml";
    const std::string colors = R"(style Day {
        background: "#123456ff";
        text: "#abcdefff";
        focus: "#778899ff";
        control: "#112233ff";
        field: "#445566ff";
        border: "#987654ff";
    })";
    for (const std::string backend : {"native", "qt", "html"}) {
        auto form = declarativeRequest;
        form["model_manifest"] = formModel.at("manifest");
        form["backend"] = backend;
        form["source_format"] = "pview";
        form["components"] = {{palettePath, colors}};
        form["source"] = R"(use Skin from "Fixture.Controls/Forms/Palette.pstyle";
view PaletteView(model: WideForm) style Skin.Day {
    Column(id: "profile") {
        Label(id: "title", text: "Profile settings");
        Button(id: "hit", label: "Hit", clicked: model.Hit);
    }
})";
        const auto direct = oracle.admitted("DirectPalette-" + backend, form, true);
        const auto header = direct.at("header").template get<std::string>();
        const auto rules = R"(
formRules {
    actionFill: border;
    actionText: text;

    html {
        mixin target { minHeight: 2.75rem; }
        Button {
            include target;
            background: actionFill;
            text: actionText;
            state hover { background: control; }
            state pressed { background: field; }
        }
        Control { state focusVisible { outline: 3px focus; } }
        when forcedColors { Button { borderColor: buttonText; } }
        when maxWidth 36rem { Form { gap: 4px; } }
    }
})";
        auto withRules = form;
        withRules["components"][palettePath] = colors + rules;
        const auto styled = oracle.admitted("FormRules-" + backend, withRules, true);
        convert(withRules, "pxml", styled);

        if (backend == "html") {
            const auto markup = styled.at("pipe_source").template get<std::string>();
            for (const auto *expected : {"SystemStyles()", "LightStyles()", "DarkStyles()",
                    "--actionFill:var(--light-border", "--actionText:var(--dark-text",
                    "min-block-size:2.75rem", "button:hover", "button:active",
                    ":focus-visible", "forced-colors:active", "@media(max-width:36rem)"})
                require(markup.find(expected) != std::string::npos,
                        std::string("missing generated form rule: ") + expected);
        } else {
            const auto output = styled.at("header").template get<std::string>();
            const std::string fill = backend == "native"
                ? "0x98 / 255.0, 0x76 / 255.0, 0x54 / 255.0" : "QPushButton { background:#987654";
            require(output != header && output.find(fill) != std::string::npos,
                    backend + " ignored the shared action palette");
        }

        for (const std::string invalid : {
                "actionFill: unsafe;", "actionText: focus; actionText: field;",
                "html { Script { text: text; } }", "html { Button { text: url; } }",
                "html { Button { include missing; } }", "html { Button { width: 9999px; } }",
                "html { when maxWidth 12em { Form { gap: 1px; } } }",
                "html { Button { state unknown { text: focus; } } }",
                "html { Button { state hover { state pressed {} } } }",
                "html { mixin a { include a; } }"}) {
            withRules["components"][palettePath] = colors + "formRules {" + invalid + "}";
            const auto failure = oracle.invoke(withRules, true);
            require(!failure.at("ok").template get<bool>() && !failure.contains("pipe_source") &&
                    !failure.contains("header") && !failure.contains("manifest"),
                    "invalid form rules produced output");
        }

        if (backend == "html") {
            const auto markup = direct.at("pipe_source").template get<std::string>();
            require(markup.find("--light-background:#123456") != std::string::npos &&
                    markup.find("--dark-background:#123456") != std::string::npos,
                    "HTML lost the imported fixed palette");
        } else {
            const std::string background = backend == "native"
                ? "0x12 / 255.0, 0x34 / 255.0, 0x56 / 255.0" : "background:#123456";
            require(header.find(background) != std::string::npos &&
                    header.find(background) != header.rfind(background),
                    backend + " lost the imported background in one appearance");
        }
        convert(form, "pxml", direct);

        form["components"][controlsPath] = xmlLibrary;
        form["source_format"] = "pxml";
        form["source"] = R"(<View name="PaletteView" model="WideForm" profile="pipelang.native-model-view.v1" style="Skin.Day">
    <Use alias="Skin" from="Fixture.Controls/Forms/Controls.pxml"/>
    <Column id="profile">
        <Label id="title" text="Profile settings"/>
        <Button id="hit" label="Hit" clicked="{model.Hit}"/>
    </Column>
</View>)";
        require(oracle.admitted("ForwardedPalette-" + backend, form, true) == direct,
                backend + " changed the forwarded form palette");
        convert(form, "pview", direct);
    }

    const std::string prefix = "<View name=\"FixtureView\" model=\"FixtureModel\" profile=\"pipelang.native-model-view.v1\">";
    std::string wide = prefix + "<Column id=\"root\">";
    for (int index = 0; index < 128; ++index)
        wide += "<Label id=\"node" + std::to_string(index) + "\" text=\"value\"/>";
    refusal("node-capacity", wide + "</Column></View>", "node or depth capacity");
    auto maximumNodes = xml;
    maximumNodes["source"] = replace(wide, "<Label id=\"node127\" text=\"value\"/>", "") + "</Column></View>";
    oracle.admitted("XmlMaximumNodes", maximumNodes, true);
    std::string deep = prefix;
    for (int index = 0; index < 9; ++index)
        deep += "<Column id=\"depth" + std::to_string(index) + "\">";
    for (int index = 0; index < 9; ++index)
        deep += "</Column>";
    refusal("depth-capacity", deep + "</View>", "node or depth capacity");
    auto maximumDepth = xml;
    maximumDepth["source"] = replace(deep, "<Column id=\"depth8\"></Column>", "") + "</View>";
    oracle.admitted("XmlMaximumDepth", maximumDepth, true);
    std::string styles = prefix;
    for (int index = 0; index < 33; ++index)
        styles += "<Style name=\"Theme" + std::to_string(index) + "\"/>";
    refusal("style-capacity", styles + "<Column id=\"root\"/></View>", "style declaration limit");
    auto maximumStyles = xml;
    maximumStyles["source"] = replace(styles, "<Style name=\"Theme32\"/>", "") + "<Column id=\"root\"/></View>";
    oracle.admitted("XmlMaximumStyles", maximumStyles, true);
    std::string tokens = prefix + "<Style name=\"Theme\">";
    for (int index = 0; index < 33; ++index)
        tokens += "<Token name=\"value" + std::to_string(index) + "\" type=\"length\" value=\"1px\"/>";
    refusal("style-token-capacity", tokens + "</Style><Column id=\"root\"/></View>", "style token limit");
    auto maximumTokens = xml;
    maximumTokens["source"] = replace(tokens, "<Token name=\"value32\" type=\"length\" value=\"1px\"/>", "")
        + "</Style><Column id=\"root\"/></View>";
    oracle.admitted("XmlMaximumStyleTokens", maximumTokens, true);
    auto maximumBytes = xml;
    maximumBytes["source"] = "<!--" + std::string(65536 - source.size() - 7, ' ') + "-->" + source;
    require(oracle.admitted("XmlMaximumSourceBytes", maximumBytes, true) == plain,
        "XML maximum-sized source changed generated behavior");
    refusal("style-semantic-error", prefix
        + "<Style name=\"Theme\"><Property name=\"gap\" value=\"#FFFFFFFF\"/></Style>"
          "<Column id=\"root\"/></View>", "style value type");
    refusal("style-unknown-parent", prefix + "<Style name=\"Theme\" extends=\"Missing\"/>"
        "<Column id=\"root\"/></View>", "unknown inherited style");
    refusal("style-trailing-declaration", prefix + "<Column id=\"root\"/><Style name=\"Theme\"/></View>");

    const std::string locationSource = "<!-- café 🏍 -->\n" + replace(source, "id=\"root\"", "id=\"root\" mystery=\"1\"");
    auto locationRequest = xml;
    locationRequest["source"] = locationSource;
    const auto location = oracle.invoke(locationRequest, true);
    const auto start = locationSource.find("mystery=");
    require(!location.at("ok").template get<bool>() && location.at("diagnostics")[0].at("code") == "PMV3001"
        && location.at("diagnostics")[0].at("start") == start
        && location.at("diagnostics")[0].at("end") == start + std::string("mystery=\"1\"").size(),
        "XML diagnostics did not retain authored UTF-8 byte offsets");
    auto semanticRequest = xml;
    const auto semanticSource = replace(source, "model.Draft.Name", "model.Draft.Missing");
    semanticRequest["source"] = semanticSource;
    const auto semantic = oracle.invoke(semanticRequest, true);
    const auto attributeStart = semanticSource.find("value=\"{bind model.Draft.Missing}\"");
    require(!semantic.at("ok").template get<bool>() && semantic.at("diagnostics")[0].at("code") == "PMV1001"
        && semantic.at("diagnostics")[0].at("start") == attributeStart,
        "shared typed checker lost the XML attribute location");

    for (const auto &format : Json::array({"xml", "vpipe", "", false, nullptr, Json::object()})) {
        auto invalidFormat = xml;
        invalidFormat["source_format"] = format;
        oracle.refused("xml/format-" + format.dump(), invalidFormat, true);
    }
    auto wrongFormat = xml;
    wrongFormat["source_format"] = "pview";
    oracle.refused("xml/no-content-sniffing", wrongFormat, true);

    const auto settingsModel = oracle.admitted("XmlSettingsModel", {
        {"protocol", "pipelang.native-model.v1"}, {"namespace", "pipelang_models"},
        {"source", oracle.source("examples/settings/Settings.pipe")}});
    auto settings = xml;
    settings["model_manifest"] = settingsModel.at("manifest");
    settings["source"] = oracle.source("examples/settings/SettingsView.pxml");
    settings["style_inspection"] = "pipelang.native-style-descriptor.v1";
    const auto settingsXml = oracle.admitted("XmlSettingsView", settings, true);
    settings["source_format"] = "pview";
    settings["source"] = oracle.source("examples/settings/SettingsView.pview");
    require(settingsXml == oracle.admitted("XmlEquivalentSettingsView", settings, true),
        "active Settings XML and declarative examples differ");
}

}
