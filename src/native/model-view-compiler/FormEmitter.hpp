// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "compiler.hpp"
#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace pipelang::model_view::forms {
using Literal = std::string (*)(const std::string &);

struct Cell {
    int line;
    int slot;
    int divisions;
};

struct Group {
    size_t first;
    size_t end;
    bool horizontal;
};

struct FormPlan {
    std::vector<Node> controls;
    std::vector<Cell> cells;
    std::vector<Group> groups;
    // Two 184px tracks and a 16px gap, or enough space for the narrowest nested leaf.
    int stackWidth = 384;
    int lines = 0;
};

[[noreturn]] inline void unsupported()
{
    throw std::runtime_error("Expected a nonempty Row or Column of labelled synchronous form controls");
}

// A primitive editor takes its name only from an adjacent label in the same Column.
inline int arrange(FormPlan &plan, const Node &parent, Cell origin)
{
    if (parent.children.empty() || parent.width || parent.height)
        unsupported();
    // Both parsers bound the entire tree, including nested groups and controls.
    std::vector<Node> siblings;
    for (auto node : parent.children) {
        if (node.kind == "Row" || node.kind == "Column") {
            siblings.push_back(std::move(node));
            continue;
        }
        if (node.width || node.height || node.sensitive || node.enabledExpression != "true" ||
            node.action.asynchronous || node.action.cancellation ||
            (!node.action.method.empty() && node.action.returnType != "void") ||
            node.identity == "action" || node.identity == "form" ||
            node.label.size() >= 4096 || node.label.find('\0') != std::string::npos ||
            (!node.value.expression.empty() && !node.value.expression.starts_with("snapshot.")))
            unsupported();
        if (node.kind == "TextField" && node.label.empty()) {
            if (parent.kind != "Column" || siblings.empty() || siblings.back().kind != "Label" || siblings.back().label.empty())
                unsupported();
            node.label = siblings.back().label;
            siblings.pop_back();
        } else if (node.kind == "Label") {
            if (node.label.empty() ? node.value.type != "string" : !node.value.expression.empty())
                unsupported();
        } else if (node.kind == "Button" || node.kind == "Toggle" || node.kind == "TextField" || node.kind == "Link") {
            if (node.label.empty())
                unsupported();
        } else {
            unsupported();
        }
        siblings.push_back(std::move(node));
    }

    const bool horizontal = parent.kind == "Row";
    const auto group = plan.groups.size();
    plan.groups.push_back({plan.controls.size(), 0, horizontal});
    int height = 0;
    for (size_t i = 0; i < siblings.size(); ++i) {
        const auto &node = siblings[i];
        Cell cell = origin;
        if (horizontal) {
            const auto count = static_cast<int>(siblings.size());
            cell.slot = origin.slot * count + static_cast<int>(i);
            cell.divisions *= count;
            // A 540px desktop surface leaves 476px plus the final 16px gutter.
            if (492 / cell.divisions - 16 < 64)
                throw std::runtime_error("form row is too narrow for a desktop control");
        } else {
            cell.line += height;
        }
        int lines = 1;
        if (node.kind == "Row" || node.kind == "Column") {
            lines = arrange(plan, node, cell);
        } else {
            plan.stackWidth = std::max(plan.stackWidth, 80 * cell.divisions - 16);
            plan.controls.push_back(node);
            plan.cells.push_back(cell);
        }
        height = horizontal ? std::max(height, lines) : height + lines;
    }
    plan.groups[group].end = plan.controls.size();
    return height;
}

inline FormPlan layout(const View &view)
{
    if ((view.style && !view.theme) || (view.root.kind != "Column" && view.root.kind != "Row"))
        unsupported();
    FormPlan plan;
    plan.lines = arrange(plan, view.root, {0, 0, 1});
    if (std::none_of(plan.controls.begin(), plan.controls.end(), [](const Node &node) {
            return node.kind == "Button";
        }))
        unsupported();
    for (const auto &node : plan.controls) {
        if (node.kind == "Link" && std::none_of(plan.controls.begin(), plan.controls.end(), [&](const Node &target) {
                return target.identity == node.target && (target.kind == "TextField" || target.kind == "Toggle");
            }))
            throw std::runtime_error("link must target a visible editor in this form");
        if (!node.description.empty() && std::none_of(plan.controls.begin(), plan.controls.end(), [&](const Node &target) {
                return target.identity == node.description && target.kind == "Label" && !target.value.expression.empty();
            }))
            throw std::runtime_error("field description must reference a bound status label");
    }
    return plan;
}

inline std::string nativePalette(const styles::ResolvedStyle &style)
{
    std::ostringstream out;
    out << "PipeViewPalette{\n";
    // Primary actions use the focus color with background text, as in HTML.
    for (const auto *role : {"background", "text", style.actionFill.c_str(), style.actionText.c_str(), "control", "field", "border", "focus"}) {
        const auto &rgb = style.properties.at(role).color;
        out << "    {0x" << rgb.substr(1, 2) << " / 255.0, 0x" << rgb.substr(3, 2)
            << " / 255.0, 0x" << rgb.substr(5, 2) << " / 255.0},\n";
    }
    return out.str() + "}";
}

inline std::string cssPalette(const FormTheme &theme)
{
    std::string result = ":root{";
    for (const auto *mode : {"light", "dark"}) {
        const auto &style = std::string_view(mode) == "light" ? theme.light : theme.dark;
        for (const auto &[role, value] : style.properties)
            result += std::string("--") + mode + "-" + role + ":" + value.color.substr(0, 7) + ";";
    }
    return result + "}";
}

inline std::string appearance(const styles::ResolvedStyle &style, const std::string &mode)
{
    const auto variable = [&](const std::string &alias, const std::string &role) {
        static const std::map<std::string, std::string> fallback = {
            {"background", "Canvas"}, {"text", "CanvasText"}, {"focus", "Highlight"},
            {"control", "ButtonFace"}, {"field", "Field"}, {"border", "ButtonText"}
        };

        return "--" + alias + ":var(--" + mode + "-" + role + ", " + fallback.at(role) + ");";
    };

    std::string rule = ":root{color-scheme:" + mode + ";";
    rule += variable("paper", "background");
    rule += variable("ink", "text");
    rule += variable("accent", "focus");
    rule += variable("soft", "control");
    rule += variable("field", "field");
    rule += variable("edge", "border");
    rule += variable("actionFill", style.actionFill);
    rule += variable("actionText", style.actionText);
    return rule + "}";
}

// Keep palette variables separate so a host can supply its own colors or
// use browser system colors when rendering a form without the palette.
inline void emitFormStyles(std::ostream &out, const FormTheme &theme, Literal literal)
{
    const auto &rules = theme.light.htmlRules;
    if (rules.empty())
        return;

    const auto light = appearance(theme.light, "light");
    const auto dark = appearance(theme.dark, "dark");
    const auto automatic = light + "@media(prefers-color-scheme:dark){" + dark + "}";

    out << "    // Begin generated form styles.\n"
        << "    private static pure string ControlRules() => " << literal(rules) << ";\n\n";

    const auto method = [&](const char *name, const std::string &preference) {
        out << "    /// <summary>Compiled form rules for " << name << ".</summary>\n"
            << "    public static pure string " << name << "() => " << literal(preference) << " + ControlRules();\n\n";
    };
    method("SystemStyles", automatic);
    method("LightStyles", light);
    method("DarkStyles", dark);
    out << "    // End generated form styles.\n\n";
}

inline std::string header(const View &view, Literal quote, bool native)
{
    const auto plan = layout(view);
    const auto &controls = plan.controls;
    std::ostringstream out;
    out << "#ifndef PIPELANG_NATIVE_FORM_MAIN\n#pragma once\n#endif\n"
        << "#include " << quote(view.modelHeader) << "\n"
        << "namespace " << view.nameSpace << " {\nstruct " << view.name << "Adapter {\n"
        << "    " << view.model << " model;\n"
        << "    static constexpr int count = " << controls.size() << ";\n};\n}\n";
    if (!native)
        return out.str();

    out << "#ifdef PIPELANG_NATIVE_FORM_MAIN\n#include <algorithm>\n#include <cstring>\n#ifdef _WIN32\n#include <windows.h>\n#else\n#include <pthread.h>\n#endif\n"
        << "#ifndef PIPELANG_FORM_PORTABLE\n#include <gio/gio.h>\n#endif\n#include <pipelang/pipeview/palette.h>\n"
        << "struct PipeViewForm : " << view.nameSpace << "::" << view.name << R"cpp(Adapter {
    bool dark = false;
    bool automatic = false;
#ifdef PIPELANG_FORM_PORTABLE
};

extern "C" int FormWatchDisplay(PipeViewForm *, int, const char *, const char *) { return 0; }
extern "C" unsigned FormPortalScheme(PipeViewForm *) { return 0; }
extern "C" int FormPreference(PipeViewForm *, const char *) { return 0; }
extern "C" int FormPollTheme() { return 0; }
#else
    GSettings *settings = nullptr;
    GDBusProxy *portal = nullptr;
    GPollFD display{};

    ~PipeViewForm()
    {
        if ((settings || portal) && display.fd >= 0)
            g_main_context_remove_poll(nullptr, &display);
        g_clear_object(&portal);
        g_clear_object(&settings);
    }
};

// Keep asynchronous replies on the proxy's context. They never borrow the
// form and cannot supersede a newer signal or a change of service owner.
static unsigned nextPortalRevision(GDBusProxy *proxy)
{
    auto *object = G_OBJECT(proxy);
    unsigned revision = GPOINTER_TO_UINT(g_object_get_data(object, "revision")) + 1;
    g_object_set_data(object, "revision", GUINT_TO_POINTER(revision));
    return revision;
}

static void cacheScheme(GDBusProxy *proxy, GVariant *value)
{
    unsigned scheme = 0;
    if (value && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32))
        scheme = g_variant_get_uint32(value);
    g_object_set_data(G_OBJECT(proxy), "color-scheme", GUINT_TO_POINTER(scheme));
}

static void readAppearance(GDBusProxy *proxy, GVariant *reply)
{
    if (!reply || !g_variant_is_of_type(reply, G_VARIANT_TYPE("(a{sa{sv}})")))
        return;
    g_autoptr(GVariant) namespaces = g_variant_get_child_value(reply, 0);
    g_autoptr(GVariant) appearance = g_variant_lookup_value(namespaces,
        "org.freedesktop.appearance", G_VARIANT_TYPE_VARDICT);
    if (appearance) {
        g_autoptr(GVariant) value = g_variant_lookup_value(appearance, "color-scheme", G_VARIANT_TYPE_UINT32);
        cacheScheme(proxy, value);
    }
}

static GVariant *appearanceRequest()
{
    const char *names[] = {"org.freedesktop.appearance", nullptr};
    return g_variant_new("(^as)", names);
}

static void portalOwnerChanged(GObject *object, GParamSpec *, gpointer)
{
    auto *proxy = G_DBUS_PROXY(object);
    const unsigned revision = nextPortalRevision(proxy);
    cacheScheme(proxy, nullptr);
    g_autofree char *owner = g_dbus_proxy_get_name_owner(proxy);
    if (!owner)
        return;
    g_dbus_proxy_call(proxy, "ReadAll", appearanceRequest(), G_DBUS_CALL_FLAGS_NO_AUTO_START,
        1000, nullptr, [](GObject *source, GAsyncResult *result, gpointer tag) {
            auto *provider = G_DBUS_PROXY(source);
            g_autoptr(GVariant) reply = g_dbus_proxy_call_finish(provider, result, nullptr);
            if (tag == g_object_get_data(source, "revision"))
                readAppearance(provider, reply);
        }, GUINT_TO_POINTER(revision));
}

static void portalSignal(GDBusProxy *proxy, const char *, const char *signal, GVariant *args, gpointer)
{
    if (std::strcmp(signal, "SettingChanged") || !g_variant_is_of_type(args, G_VARIANT_TYPE("(ssv)")))
        return;
    const char *group;
    const char *key;
    g_autoptr(GVariant) value = nullptr;
    g_variant_get(args, "(&s&sv)", &group, &key, &value);
    if (std::strcmp(group, "org.freedesktop.appearance") || std::strcmp(key, "color-scheme"))
        return;
    nextPortalRevision(proxy);
    cacheScheme(proxy, value);
}

static GDBusProxy *watchPortal()
{
    const auto flags = static_cast<GDBusProxyFlags>(G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES |
        G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START_AT_CONSTRUCTION);
    auto *proxy = g_dbus_proxy_new_for_bus_sync(G_BUS_TYPE_SESSION, flags, nullptr,
        "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.Settings", nullptr, nullptr);
    if (proxy) {
        g_signal_connect(proxy, "g-signal", G_CALLBACK(portalSignal), nullptr);
        g_signal_connect(proxy, "notify::g-name-owner", G_CALLBACK(portalOwnerChanged), nullptr);
        // ReadAll works with both portal versions. Bound the initial read before first paint.
        g_autoptr(GVariant) reply = g_dbus_proxy_call_sync(proxy, "ReadAll", appearanceRequest(),
            G_DBUS_CALL_FLAGS_NONE, 350, nullptr, nullptr);
        readAppearance(proxy, reply);
    }
    return proxy;
}

extern "C" int FormWatchDisplay(PipeViewForm *form, int fd, const char *schemaName, const char *key)
{
    if (!form->automatic)
        return 0;
    form->portal = watchPortal();
    auto *source = g_settings_schema_source_get_default();
    if (source) {
        g_autoptr(GSettingsSchema) schema = g_settings_schema_source_lookup(source, schemaName, true);
        if (schema && g_settings_schema_has_key(schema, key))
            form->settings = g_settings_new_full(schema, nullptr, nullptr);
    }
    if (!form->settings && !form->portal)
        return 0;
    form->display = {fd, G_IO_IN, 0};
    if (fd >= 0)
        g_main_context_add_poll(nullptr, &form->display, G_PRIORITY_DEFAULT);
    return 1;
}

extern "C" unsigned FormPortalScheme(PipeViewForm *form)
{
    if (!form->portal)
        return 0;
    return GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(form->portal), "color-scheme"));
}

extern "C" int FormPreference(PipeViewForm *form, const char *key)
{
    return form->settings ? g_settings_get_enum(form->settings, key) : 0;
}

extern "C" int FormPollTheme() { return g_main_context_iteration(nullptr, false); }
#endif

extern "C" unsigned long FormOwner()
{
#ifdef _WIN32
    return GetCurrentThreadId();
#elif defined(__APPLE__)
    return reinterpret_cast<unsigned long>(pthread_self());
#else
    return pthread_self();
#endif
}

extern "C" void FormSetDark(PipeViewForm *form, int dark)
{
    form->dark = dark != 0;
}
)cpp";
    if (view.theme) {
        out << "static constexpr auto lightPalette = " << nativePalette(view.theme->light) << ";\n"
            << "static constexpr auto darkPalette = " << nativePalette(view.theme->dark) << ";\n";
    } else {
        // Retain the original standalone colors for views without a theme.
        out << R"cpp(static constexpr PipeViewPalette lightPalette{
    {0.97, 0.98, 1.0}, {0.08, 0.14, 0.23}, {0.09, 0.30, 0.65}, {1.0, 1.0, 1.0},
    {0.85, 0.91, 1.0}, {1.0, 1.0, 1.0}, {0.23, 0.32, 0.45}, {0.04, 0.37, 0.82}
};
static constexpr auto darkPalette = lightPalette;
)cpp";
    }
    out << R"cpp(
extern "C" void FormColors(PipeViewForm *form, PipeViewPalette *palette)
{
    *palette = form->dark ? darkPalette : lightPalette;
}

extern "C" int FormCount()
{
    return PipeViewForm::count;
}

struct FormCell {
    int line;
    int slot;
    int divisions;
};
static constexpr FormCell cells[] = {
)cpp";
    for (const auto &cell : plan.cells) {
        out << "    {" << cell.line << ", " << cell.slot << ", " << cell.divisions << "},\n";
    }
    out << "};\nstatic constexpr int stackWidth = " << plan.stackWidth + 64 << ";\n"
        << "extern \"C\" int FormLines(int width)\n{\n"
        << "    return width < stackWidth ? FormCount() : " << plan.lines << ";\n}\n";
    out << R"cpp(
extern "C" int FormLine(int index, int width)
{
    return width < stackWidth ? index : cells[index].line;
}

// Divide the usable width plus one gutter, then remove the trailing gutter.
extern "C" int FormLeft(int index, int width)
{
    if (width < stackWidth)
        return 32;
    const auto &cell = cells[index];
    const int pitch = width - 48;
    return 32 + pitch * cell.slot / cell.divisions;
}

extern "C" int FormRight(int index, int width)
{
    if (width < stackWidth)
        return std::max(33, width - 32);
    const auto &cell = cells[index];
    const int pitch = width - 48;
    return 16 + pitch * (cell.slot + 1) / cell.divisions;
}

extern "C" int FormKind(int index)
{
    switch (index) {
)cpp";
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto &kind = controls[i].kind;
        int tag = 0;
        if (kind == "TextField")
            tag = 1;
        else if (kind == "Toggle")
            tag = 2;
        else if (kind == "Button")
            tag = 3;
        else if (kind == "Link")
            tag = 4;
        if (controls[i].secondary)
            tag = 5;
        out << "    case " << i << ": return " << tag << ";\n";
    }
    out << R"cpp(    default: return -1;
    }
}

extern "C" int FormTarget(int index)
{
    switch (index) {
)cpp";
    for (size_t i = 0; i < controls.size(); ++i) {
        if (controls[i].kind != "Link")
            continue;
        const auto target = std::find_if(controls.begin(), controls.end(), [&](const Node &node) {
            return node.identity == controls[i].target;
        });
        out << "    case " << i << ": return " << (target - controls.begin()) << ";\n";
    }
    out << R"cpp(    default: return -1;
    }
}

extern "C" int FormText(PipeViewForm *form, int index, int value, char *buffer, int capacity)
{
    const auto snapshot = form->model.snapshot();
    std::string text;
    switch (index) {
)cpp";
    const auto &heading = controls.front();
    const auto title = heading.kind == "Label" && !heading.label.empty() ? heading.label : "PipeView";
    out << "    case -1: text = " << quote(title) << "; break;\n";
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto &node = controls[i];
        out << "    case " << i << ":\n        text = ";
        if (node.kind == "TextField")
            out << "value ? " << node.value.expression << " : ";
        if (node.kind == "Toggle")
            out << "value ? std::to_string(" << node.value.expression << ") : ";
        out << (node.label.empty() ? node.value.expression : quote(node.label)) << ";\n        break;\n";
    }
    out << R"cpp(    default: return 1;
    }
    if (capacity <= 0 || text.size() >= static_cast<size_t>(capacity))
        return 1;
    std::memcpy(buffer, text.c_str(), text.size() + 1);
    return 0;
}

static size_t FormUtf16Length(const std::string &text)
{
    size_t units = 0;
    for (unsigned char byte : text) {
        if ((byte & 0xc0) != 0x80)
            units += byte >= 0xf0 ? 2 : 1;
    }
    return units;
}

extern "C" int FormChange(PipeViewForm *form, int index, unsigned long key)
{
    const auto snapshot = form->model.snapshot();
    switch (index) {
)cpp";
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto &node = controls[i];
        if (node.kind == "Label" || node.kind == "Link")
            continue;
        out << "    case " << i << ": {\n";
        std::string argument;
        if (node.kind == "TextField") {
            out << "        auto text = " << node.value.expression << ";\n"
                << R"cpp(        if (key == 8 && !text.empty()) {
            size_t start = text.size() - 1;
            while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xc0) == 0x80)
                --start;
            text.erase(start);
        } else if (key >= 32 && key <= 126 && FormUtf16Length(text) < )cpp" << node.maxLength << R"cpp() {
            text.push_back(static_cast<char>(key));
        } else {
            return 0;
        }
)cpp";
            argument = "text";
        } else if (node.kind == "Toggle") {
            argument = "!" + node.value.expression;
        }
        out << "        return form->model." << node.action.method << "(" << argument
            << ").is_success() ? 0 : 1;\n    }\n";
    }
    out << R"cpp(    default: return 1;
    }
}

#ifndef PIPELANG_FORM_PORTABLE
extern "C" int pipelang_form_run(pthread_t owner, PipeViewForm *form) noexcept;
#endif
#if defined(PIPELANG_FORM_WAYLAND) || defined(PIPELANG_FORM_PORTABLE)
#define SDL_MAIN_HANDLED
#if __has_include(<SDL.h>)
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif
extern "C" int pipelang_wayland_run(unsigned long owner, PipeViewForm *form) noexcept;
#endif

int main(int argc, char **argv)
{
    PipeViewForm form;
    if (argc == 1 || (argc == 2 && std::strcmp(argv[1], "--theme=system") == 0))
        form.automatic = true;
    else if (argc == 2 && std::strcmp(argv[1], "--theme=dark") == 0)
        form.dark = true;
    else if (argc > 1 && (argc != 2 || std::strcmp(argv[1], "--theme=light") != 0))
        return 2;
#ifdef PIPELANG_FORM_PORTABLE
    SDL_SetMainReady();
    const int status = pipelang_wayland_run(FormOwner(), &form);
    SDL_Quit();
    return status;
#else
#ifdef PIPELANG_FORM_WAYLAND
    const char *wayland = g_getenv("WAYLAND_DISPLAY");
    const char *socket = g_getenv("WAYLAND_SOCKET");
    if ((wayland && *wayland) || (socket && *socket)) {
        if (SDL_setenv("SDL_VIDEODRIVER", "wayland", 1) != 0 ||
            SDL_setenv("SDL_VIDEO_WAYLAND_ALLOW_LIBDECOR", "0", 1) != 0)
            return 1;
        const int status = pipelang_wayland_run(FormOwner(), &form);
        SDL_Quit();
        return status;
    }
#endif
    return pipelang_form_run(pthread_self(), &form);
#endif
}
#endif
)cpp";
    return out.str();
}

inline std::string html(const View &view, Literal literal, Literal escape)
{
    const auto plan = layout(view);
    const auto &controls = plan.controls;
    std::ostringstream out;
    out << "module PipeView.Generated." << view.name << ";\n\nimport " << view.model
        << ";\n\npublic Class " << view.name << "Adapter {\n";
    if (view.theme) {
        out << "    /// <summary>CSS variables for the imported light and dark palettes.</summary>\n"
            << "    public static pure string Palette() => " << literal(cssPalette(*view.theme)) << ";\n\n";
        emitFormStyles(out, *view.theme, literal);
    }
    const std::string css =
        ".pv-form{container-type:inline-size;min-width:0;}"
        ".pv-column,.pv-row,.pv-editor{display:grid;gap:16px;align-content:start;min-width:0;}"
        ".pv-editor{gap:.4rem;}"
        ".pv-row{grid-auto-flow:column;grid-auto-columns:minmax(0,1fr);align-items:start;}"
        ".pv-form *{min-width:0;}"
        "@container (width < " + std::to_string(plan.stackWidth) + "px){.pv-row{grid-auto-flow:row;}}";
    out << "    /// <summary>Responsive grid rules for the generated controls.</summary>\n"
        << "    public static pure string Layout() => " << literal(css) << ";\n\n";
    // Each UTF-16 unit needs at most three UTF-8 bytes, each escaped as %HH.
    size_t maximumBodyBytes = std::string("action=").size();
    size_t longestAction = 0;
    for (const auto &node : controls) {
        if (node.kind == "Button")
            longestAction = std::max(longestAction, node.identity.size());
        else if (node.kind == "TextField")
            maximumBodyBytes += node.identity.size() + 2 + 9 * node.maxLength;
        else if (node.kind == "Toggle")
            maximumBodyBytes += node.identity.size() + 3;
    }
    out << "    private const int MaximumBodyBytes = " << maximumBodyBytes + longestAction << ";\n"
        << R"pipe(
    private static pure string Escape(string text) {
        string result = "";
        var bytes = ByteBuffer.FromUtf8(text);
        int start = 0;
        for (int index = 0; index < bytes.Length; index = index + 1) {
            var code = bytes.At(index);
            if (code != 38u && code != 60u && code != 62u && code != 34u)
                continue;
            result = result + string.Utf8Slice(text, start, index - start);
            start = index + 1;
            string character = string.Utf8Slice(text, index, 1);
            if (character == "&")
                result = result + "&amp;";
            else if (character == "<")
                result = result + "&lt;";
            else if (character == ">")
                result = result + "&gt;";
            else if (character == "\"")
                result = result + "&quot;";
        }
        return result + string.Utf8Slice(text, start, bytes.Length - start);
    }

    private static pure int Hex(string digit) {
        int upper = string.Utf8IndexOf("0123456789ABCDEF", digit, 0);
        if (upper >= 0)
            return upper;
        return string.Utf8IndexOf("0123456789abcdef", digit, 0);
    }

    private static Dictionary<string,string> Fields(ByteBuffer body) {
        var fields = Dictionary<string,string>.Empty();
        var invalid = Dictionary<string,string>.Empty();
        if (body.Length > MaximumBodyBytes)
            return invalid;
        for (int offset = 0; offset < body.Length; offset = offset + 1) {
            if (body.At(offset) < 32u || body.At(offset) > 126u)
                return invalid;
        }
        string text = body.DecodeUtf8();
        int start = 0;
        while (start < body.Length) {
            int equals = string.Utf8IndexOf(text, "=", start);
            if (equals <= start)
                return invalid;
            if (equals - start > 128)
                return invalid;
            string name = string.Utf8Slice(text, start, equals - start);
            if (fields.ContainsKey(name))
                return invalid;
            var value = ByteBuffer.Empty();
            int index = equals + 1;
            while (index < body.Length && body.At(index) != 38u) {
                var character = body.At(index);
                if (character == 37u) {
                    if (index + 2 >= body.Length)
                        return invalid;
                    int high = Hex(string.Utf8Slice(text, index + 1, 1));
                    int low = Hex(string.Utf8Slice(text, index + 2, 1));
                    int code = high * 16 + low;
                    if (high < 0 || low < 0 || code < 32 || code == 127)
                        return invalid;
                    character = uint32.FromInt(code);
                    index = index + 2;
                } else if (character == 43u) {
                    character = 32u;
                }
                if (value.Length >= 384)
                    return invalid;
                value.Add(character);
                index = index + 1;
            }
            if (index == body.Length - 1)
                return invalid;
            try {
                fields.Add(name, value.DecodeUtf8());
            } catch (Error error) {
                return invalid;
            }
            start = index + 1;
        }
        return fields;
    }

    // DecodeUtf8 has already validated these strings. Count leading bytes
    // once for BMP characters and twice for supplementary characters.
    private static pure int Utf16Length(string text) {
        int units = 0;
        int length = string.Utf8Length(text);
        for (int index = 0; index < length; index = index + 1) {
            int code = string.ByteAtOr(text, index, -1);
            if (code >= 240)
                units = units + 2;
            else if (code < 128 || code >= 192)
                units = units + 1;
        }
        return units;
    }

    private static pure bool Valid(Dictionary<string,string> fields) {
        if (!fields.ContainsKey("action"))
            return false;
        int expected = 1;
)pipe";
    for (const auto &node : controls) {
        const auto id = literal(node.identity);
        if (node.kind == "TextField")
            out << "        if (!fields.ContainsKey(" << id << ") || Utf16Length(fields.At("
                << id << ")) > " << node.maxLength << ")\n            return false;\n        expected = expected + 1;\n";
        if (node.kind == "Toggle")
            out << "        if (fields.ContainsKey(" << id << ")) {\n            if (fields.At(" << id
                << ") != \"1\")\n                return false;\n            expected = expected + 1;\n        }\n";
    }
    out << "        if (fields.Count != expected)\n            return false;\n";
    for (const auto &node : controls) {
        if (node.kind == "Button")
            out << "        if (fields.At(\"action\") == " << literal(node.identity) << ")\n            return true;\n";
    }
    out << "        return false;\n    }\n\n"
        << "    public static bool MatchesAction(ByteBuffer body) => Valid(Fields(body));\n\n"
        << "    public static Result<bool,string> Submit(" << view.model << " instance, ByteBuffer body) {\n"
        << "        var fields = Fields(body);\n        if (!Valid(fields))\n"
        << "            return Result<bool,string>.Success(false);\n";
    for (const auto &node : controls) {
        if (node.kind == "TextField" || node.kind == "Toggle")
            out << "        instance." << node.action.method << "(fields."
                << (node.kind == "Toggle" ? "ContainsKey" : "At") << "(" << literal(node.identity) << "));\n";
    }
    for (const auto &node : controls) {
        if (node.kind == "Button")
            out << "        if (fields.At(\"action\") == " << literal(node.identity) << ")\n"
                << "            instance." << node.action.method << "();\n";
    }
    out << "        return Result<bool,string>.Success(true);\n    }\n\n"
        << "    public static pure string Html(" << view.model << " instance) {\n        string markup = \"\";\n";
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto &node = controls[i];
        std::string opening;
        if (i == 0)
            opening = "<div class=\"pv-form\">";
        for (const auto &group : plan.groups) {
            if (group.first != i)
                continue;
            opening += group.horizontal ? "<div class=\"pv-row\">" : "<div class=\"pv-column\">";
        }
        if (node.kind == "TextField")
            opening += "<div class=\"pv-editor\">";
        if (!opening.empty())
            out << "        markup = markup + " << literal(opening) << ";\n";
        const auto &id = node.identity;
        const auto label = escape(node.label);
        const auto &value = node.value.sourceExpression;
        const auto attributes = " id=\"" + id + "\" name=\"" + id + "\"";
        out << "        markup = markup + ";
        if (node.kind == "Button") {
            const std::string appearance = node.secondary ? " class=\"secondary\"" : "";
            out << literal("<button type=\"submit\" name=\"action\" value=\"" + id + "\"" + appearance + ">" + label + "</button>");
        } else if (node.kind == "Link") {
            out << literal("<a id=\"" + id + "\" href=\"#" + node.target + "\">" + label + "</a>");
        } else if (node.kind == "TextField") {
            const auto description = node.description.empty() ? "" : " aria-describedby=\"" + node.description + "\"";
            out << literal("<label for=\"" + id + "\">" + label + "</label><input type=\"text\"" +
                attributes + description + " maxlength=\"" + std::to_string(node.maxLength) + "\" value=\"") << " + Escape(" << value << ") + \"\\\">\"";
        } else if (node.kind == "Toggle") {
            out << literal("<label><input type=\"checkbox\"" + attributes + " value=\"1\"") << ";\n"
                << "        if (" << value << ")\n            markup = markup + \" checked\";\n"
                << "        markup = markup + " << literal("> " + label + "</label>");
        } else if (value.empty()) {
            out << literal("<h1>" + label + "</h1>");
        } else {
            out << literal("<output id=\"" + id + "\" role=\"status\">") << " + Escape(" << value << ") + \"</output>\"";
        }
        out << ";\n";
        std::string closing;
        if (node.kind == "TextField")
            closing += "</div>";
        for (const auto &group : plan.groups) {
            if (group.end == i + 1)
                closing += "</div>";
        }
        if (i + 1 == controls.size())
            closing += "</div>";
        if (!closing.empty())
            out << "        markup = markup + " << literal(closing) << ";\n";
    }
    out << "        return markup;\n    }\n}\n";
    return out.str();
}
} // namespace pipelang::model_view::forms
