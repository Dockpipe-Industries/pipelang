// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "compiler.hpp"
#include "../lexer/lexer.hpp"
#include <stdexcept>

namespace pipelang::model_view::conversion {

// Emit only after type checking. Keep the spelling of imports, component
// arguments and style declarations, which are expanded in the resolved View.
inline std::string declarative(const std::vector<native::Token> &tokens)
{
    std::string result;
    unsigned depth = 0;
    std::string previous;
    for (const auto &token : tokens) {
        const auto &kind = token.kind;
        if (kind == "eof")
            break;
        if (kind == "rbrace")
            --depth;
        if (result.empty() || result.back() == '\n')
            result.append(depth * 4, ' ');
        else if (kind != "comma" && kind != "semicolon" && kind != "colon" && kind != "dot" &&
                 kind != "lparen" && kind != "rparen" && previous != "lparen" && previous != "dot" &&
                 !(kind == "identifier" && (previous == "integer" || previous == "float")))
            result += ' ';
        result += kind == "text" ? Json(token.literal).dump() : token.literal;
        if (kind == "lbrace")
            ++depth;
        if (kind == "lbrace" || kind == "rbrace" || kind == "semicolon")
            result += '\n';
        previous = kind;
    }
    return result;
}

class XmlWriter {
public:
    explicit XmlWriter(const std::vector<native::Token> &tokens) : tokens_(tokens) {}

    std::string library()
    {
        std::string output = "<Library profile=\"pipelang.native-model-view.v1\">\n";
        if (accept("styles")) {
            expect("from");
            output += "    <Styles" + attribute("from", next()) + "/>\n";
            expect(";");
        }
        while (accept("style"))
            output += style();
        while (accept("component")) {
            output += "    <Component" + attribute("name", next());
            expect(":");
            output += attribute("kind", next());
            expect("(");
            do {
                const auto name = next();
                expect(":");
                output += attribute(name, next());
            } while (accept(","));
            expect(")");
            expect(";");
            output += "/>\n";
        }
        if (peek().kind != "eof")
            throw std::runtime_error("unexpected trailing library syntax");
        return output + "</Library>\n";
    }

    std::string write()
    {
        std::string declarations;
        while (accept("use")) {
            declarations += "    <Use" + attribute("alias", next());
            expect("from");
            declarations += attribute("from", next()) + "/>\n";
            expect(";");
        }
        while (accept("style"))
            declarations += style();
        expect("view");
        std::string output = "<View" + attribute("name", next());
        expect("(");
        expect("model");
        expect(":");
        output += attribute("model", next());
        expect(")");
        output += " profile=\"pipelang.native-model-view.v1\"";
        if (accept("style"))
            output += attribute("style", qualified());
        if (accept("theme")) {
            expect("(");
            for (const auto *mode : {"light", "dark"}) {
                expect(mode);
                expect(":");
                output += attribute(mode, qualified());
                if (peek().literal != ")")
                    expect(",");
            }
            expect(")");
        }
        expect("{");
        output += ">\n" + declarations + element(1) + "</View>\n";
        expect("}");
        if (peek().kind != "eof")
            throw std::runtime_error("unexpected trailing view syntax");
        return output;
    }

private:
    const std::vector<native::Token> &tokens_;
    std::size_t index_ = 0;

    const native::Token &peek() const { return tokens_.at(index_); }
    std::string next() { return tokens_.at(index_++).literal; }

    bool accept(const std::string &literal)
    {
        if (peek().kind == "text" || peek().literal != literal)
            return false;
        ++index_;
        return true;
    }

    void expect(const std::string &literal)
    {
        if (!accept(literal))
            throw std::runtime_error("expected " + literal + " during XML conversion");
    }

    static std::string attribute(const std::string &name, const std::string &value)
    {
        std::string result = " " + name + "=\"";
        for (char character : value) {
            switch (character) {
            case '&': result += "&amp;"; break;
            case '<': result += "&lt;"; break;
            case '>': result += "&gt;"; break;
            case '"': result += "&quot;"; break;
            case '\t': result += "&#9;"; break;
            case '\n': result += "&#10;"; break;
            case '\r': result += "&#13;"; break;
            default: result += character;
            }
        }
        return result + '"';
    }

    std::string qualified()
    {
        auto result = next();
        if (accept("."))
            result += "." + next();
        return result;
    }

    std::string style()
    {
        std::string result = "    <Style" + attribute("name", next());
        if (accept("extends"))
            result += attribute("extends", next());
        result += ">\n";
        expect("{");
        while (!accept("}")) {
            const bool overriding = accept("override");
            const bool token = accept("token");
            result += token ? "        <Token" : "        <Property";
            result += attribute("name", next());
            expect(":");
            if (token) {
                result += attribute("type", next());
                expect("=");
            }
            std::string value = next();
            if (peek().kind == "identifier")
                value += next();
            result += attribute("value", value);
            if (overriding)
                result += " override=\"true\"";
            result += "/>\n";
            expect(";");
        }
        accept(";");
        return result + "    </Style>\n";
    }

    std::string argument(bool imported)
    {
        if (peek().kind == "text") {
            auto literal = next();
            if (imported && literal.starts_with("{"))
                literal.insert(0, "{");
            return literal;
        }
        if (peek().kind != "identifier")
            return next();
        std::string result = "{";
        if (accept("bind"))
            result += "bind ";
        result += next();
        while (accept("."))
            result += "." + next();
        if (accept("(")) {
            expect(")");
            result += "()";
        }
        return result + "}";
    }

    std::string element(unsigned depth)
    {
        const auto name = qualified();
        const std::string indent(depth * 4, ' ');
        std::string result = indent + "<" + name;
        expect("(");
        do {
            const auto property = next();
            expect(":");
            result += attribute(property, argument(name.find('.') != std::string::npos));
        } while (accept(","));
        expect(")");
        if (accept(";"))
            return result + "/>\n";
        expect("{");
        result += ">\n";
        while (!accept("}"))
            result += element(depth + 1);
        accept(";");
        return result + indent + "</" + name + ">\n";
    }
};

}
