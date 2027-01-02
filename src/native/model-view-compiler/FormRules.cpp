// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "styles.hpp"
#include <charconv>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string_view>

namespace pipelang::model_view::styles {
const PaletteBinding &binding(PaletteRole role)
{
    for (const auto &entry : paletteBindings) {
        if (entry.role == role)
            return entry;
    }

    throw std::logic_error("invalid palette role");
}

namespace {
using Token = native::Token;
using Names = std::map<std::string, std::string>;

// Only compiler-owned selectors and values reach the document. Never interpolate
// arbitrary selector text, quoted strings or URLs from a package.
const Names selectors = {
    {"Page", "body"}, {"Form", "form"}, {"FormChild", "form>*"},
    {"Input", "input"}, {"TextField", "input[type=text]"}, {"Toggle", "input[type=checkbox]"},
    {"ToggleLabel", "label:has(input)"}, {"Button", "button"}, {"Secondary", "button.secondary"},
    {"Link", "a"}, {"Output", "output"}, {"Control", "*"}
};
const Names states = {
    {"hover", ":hover"}, {"pressed", ":active"}, {"focusVisible", ":focus-visible"},
    {"disabled", ":disabled"}, {"checked", ":checked"}
};
const Names sizes = {
    {"gap", "gap"}, {"padding", "padding"}, {"paddingInline", "padding-inline"},
    {"paddingBlock", "padding-block"}, {"minWidth", "min-inline-size"},
    {"minHeight", "min-block-size"}, {"width", "inline-size"}, {"height", "block-size"},
    {"outlineOffset", "outline-offset"}, {"radius", "border-radius"}, {"fontSize", "font-size"}
};
const Names colors = {
    {"text", "color"}, {"background", "background"}, {"accent", "accent-color"},
    {"borderColor", "border-color"}, {"outlineColor", "outline-color"}
};
const std::map<std::string, Names> keywords = {
    {"layout", {{"grid", "display:grid"}}},
    {"wrap", {{"anywhere", "overflow-wrap:anywhere"}}},
    {"align", {{"center", "align-content:center"}, {"middle", "vertical-align:middle"}}},
    {"font", {{"system", "font-family:system-ui"}, {"inherit", "font:inherit"}}},
    {"weight", {{"semibold", "font-weight:600"}, {"normal", "font-weight:400"}}}
};

[[noreturn]] void reject(const Token &where, const std::string &message)
{
    throw Failure{message, where.start, where.end};
}

const PaletteBinding &parseRole(const Token &name)
{
    for (const auto &entry : paletteBindings) {
        if (entry.name == name.literal)
            return entry;
    }

    reject(name, "unknown form palette role: " + name.literal);
}

std::string lookup(const Names &names, const Token &name)
{
    const auto entry = names.find(name.literal);
    if (entry == names.end())
        reject(name, "unsupported form style name: " + name.literal);

    return entry->second;
}

class FormRuleParser {
public:
    FormRuleParser(const std::vector<Token> &tokens, std::size_t &index)
        : tokens_(tokens), index_(index) {}

    void apply(StyleSet &styles)
    {
        if (!consume("formRules"))
            return;

        take("lbrace");
        std::set<std::string> members;
        while (peek().kind != "rbrace") {
            const auto name = take("identifier");
            if (!members.insert(name.literal).second)
                reject(name, "duplicate form rule");

            if (name.literal == "html") {
                rules(false);
                continue;
            }

            if (name.literal != "actionFill" && name.literal != "actionText")
                reject(name, "unknown shared action role");

            take("colon");
            const auto role = parseRole(take("identifier")).role;
            take("semicolon");
            if (name.literal == "actionFill")
                fill_ = role;
            else
                text_ = role;
        }
        take("rbrace");

        for (auto &[name, style] : styles) {
            style.actionFill = fill_;
            style.actionText = text_;
            style.htmlRules = css_;
        }
    }

private:
    const std::vector<Token> &tokens_;
    std::size_t &index_;
    PaletteRole fill_ = PaletteRole::Focus;
    PaletteRole text_ = PaletteRole::Background;
    std::string css_;
    Names mixins_;
    std::size_t expanded_ = 0;

    const Token &peek() const { return tokens_.at(index_); }

    Token take(const char *kind)
    {
        if (peek().kind != kind)
            reject(peek(), std::string("expected ") + kind + " in form rules");
        return tokens_[index_++];
    }

    bool consume(std::string_view name)
    {
        if (peek().kind != "identifier" || peek().literal != name)
            return false;

        ++index_;
        return true;
    }

    std::string length()
    {
        const auto number = peek();
        if (number.kind != "integer" && number.kind != "float")
            reject(number, "expected nonnegative form length");
        ++index_;

        double parsed = 0;
        const auto end = number.literal.data() + number.literal.size();
        const auto converted = std::from_chars(number.literal.data(), end, parsed, std::chars_format::fixed);
        if (converted.ec != std::errc{} || converted.ptr != end || !std::isfinite(parsed) || parsed > 4096)
            reject(number, "form length must be between zero and 4096");

        const auto unit = take("identifier");
        if (unit.literal != "px" && unit.literal != "rem")
            reject(unit, "expected px or rem");
        return number.literal + unit.literal;
    }

    std::string color()
    {
        const auto name = take("identifier");
        if (name.literal == "highlight")
            return "Highlight";
        if (name.literal == "buttonText")
            return "ButtonText";
        if (name.literal == "transparent")
            return "transparent";

        if (name.literal == "actionFill" || name.literal == "actionText")
            return "var(--" + name.literal + ")";

        return std::string("var(--") + parseRole(name).cssAlias + ")";
    }

    std::string declaration(const Token &property)
    {
        const auto &name = property.literal;
        take("colon");
        if (colors.count(name))
            return colors.at(name) + ":" + color();
        if (sizes.count(name))
            return sizes.at(name) + ":" + length();
        if (name == "border" || name == "outline") {
            const auto width = length();
            return name + ":" + width + " solid " + color();
        }

        const auto options = keywords.find(name);
        if (options == keywords.end())
            reject(property, "unknown HTML form property");
        return lookup(options->second, take("identifier"));
    }

    void append(std::string &destination, const std::string &value)
    {
        // Charge intermediate expansions as well as output. A chain of mixins
        // cannot multiply a small input into an unbounded generated literal.
        expanded_ += value.size();
        if (expanded_ > 16384)
            reject(peek(), "form rule expansion exceeds 16384 bytes");
        destination += value;
    }

    std::string block(const std::string &selector)
    {
        take("lbrace");
        std::string properties;
        std::string interactions;
        std::set<std::string> assigned;
        while (peek().kind != "rbrace") {
            if (consume("include")) {
                append(properties, lookup(mixins_, take("identifier")));
            } else if (!selector.empty() && consume("state")) {
                const auto suffix = lookup(states, take("identifier"));
                const auto body = block({});
                append(interactions, selector + suffix + "{" + body + "}");
                continue;
            } else {
                const auto property = take("identifier");
                if (!assigned.insert(property.literal).second)
                    reject(property, "duplicate form property");
                append(properties, declaration(property) + ";");
            }
            take("semicolon");
        }
        take("rbrace");

        if (selector.empty())
            return properties;
        if (properties.empty())
            return interactions;
        return selector + "{" + properties + "}" + interactions;
    }

    void rules(bool conditional)
    {
        take("lbrace");
        while (peek().kind != "rbrace") {
            if (!conditional && consume("mixin")) {
                const auto name = take("identifier");
                if (mixins_.size() >= 32 || mixins_.count(name.literal))
                    reject(name, "duplicate or excessive form mixin");
                mixins_.emplace(name.literal, block({}));
            } else if (!conditional && consume("when")) {
                const auto condition = take("identifier");
                if (condition.literal == "forcedColors")
                    append(css_, "@media(forced-colors:active){");
                else if (condition.literal == "maxWidth")
                    append(css_, "@media(max-width:" + length() + "){");
                else
                    reject(condition, "unknown form condition");

                rules(true);
                append(css_, "}");
            } else {
                const auto selector = lookup(selectors, take("identifier"));
                append(css_, block(selector));
            }
        }
        take("rbrace");
    }
};
}

void applyFormRules(StyleSet &styles, const std::vector<Token> &tokens, std::size_t &index)
{
    FormRuleParser(tokens, index).apply(styles);
}
}
