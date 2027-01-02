// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../lexer/lexer.hpp"
#include <map>
#include <optional>
#include <string>

namespace pipelang::model_view::styles {
enum class PaletteRole { Background, Text, Focus, Control, Field, Border };

struct PaletteBinding {
    PaletteRole role;
    const char *name;
    const char *cssAlias;
    const char *systemColor;
};

inline constexpr PaletteBinding paletteBindings[] = {
    {PaletteRole::Background, "background", "paper", "Canvas"},
    {PaletteRole::Text, "text", "ink", "CanvasText"},
    {PaletteRole::Focus, "focus", "accent", "Highlight"},
    {PaletteRole::Control, "control", "soft", "ButtonFace"},
    {PaletteRole::Field, "field", "field", "Field"},
    {PaletteRole::Border, "border", "edge", "ButtonText"}
};

const PaletteBinding &binding(PaletteRole role);

enum class ValueKind { Length, Color };
struct Value {
    ValueKind kind = ValueKind::Length;
    double length = 0;
    std::string color;
};
struct ResolvedStyle {
    std::string name;
    std::map<std::string, Value> properties;
    PaletteRole actionFill = PaletteRole::Focus;
    PaletteRole actionText = PaletteRole::Background;
    std::string htmlRules;
};
struct Failure {
    std::string message;
    std::size_t start;
    std::size_t end;
};
using StyleSet = std::map<std::string, ResolvedStyle>;
void applyFormRules(StyleSet &styles, const std::vector<native::Token> &tokens, std::size_t &index);
// Consume and validate every leading declaration, including unselected styles.
StyleSet parse(const std::vector<native::Token> &tokens, std::size_t &index);
StyleSet parseSheet(const std::vector<native::Token> &tokens, std::size_t &index);
// Consume an optional `style Name` after the view model parameter list.
std::optional<ResolvedStyle> selection(const StyleSet &styles,
                                     const std::vector<native::Token> &tokens,
                                     std::size_t &index);
}
