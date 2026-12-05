// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "DocumentationMarkup.hpp"
#include "compiler.hpp"

#include <array>
#include <charconv>
#include <cstdint>
#include <utility>

namespace pipelang::models {
namespace {

bool space(char character)
{
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

bool xmlCharacter(std::uint32_t scalar)
{
    return scalar == 9 || scalar == 10 || scalar == 13 ||
           (scalar >= 0x20 && scalar <= 0xd7ff) ||
           (scalar >= 0xe000 && scalar <= 0xfffd) ||
           (scalar >= 0x10000 && scalar <= 0x10ffff);
}

class MarkupParser final {
public:
    MarkupParser(std::string_view text, const std::vector<std::size_t>& sourceOffsets)
        : text_(text), sourceOffsets_(sourceOffsets)
    {
    }

    std::vector<DocumentationSection> parse()
    {
        std::vector<DocumentationSection> sections;
        skipSpace();
        while (position_ < text_.size()) {
            const auto offset = sourceOffset();
            expect("<");
            auto kind = identifier();
            std::string name;
            if (kind == "param" || kind == "typeparam") {
                name = attribute("name");
            } else if (kind != "summary" && kind != "remarks" && kind != "returns" && kind != "example") {
                fail("unsupported documentation section");
            }
            skipSpace();
            expect(">");
            DocumentationSection section{std::move(kind), std::move(name), {}, offset, {}};
            while (!peek("</")) {
                if (position_ == text_.size())
                    fail("unclosed documentation section");
                const auto referenceOffset = sourceOffset();
                if (take("<see")) {
                    auto spelling = attribute("cref");
                    skipSpace();
                    expect("/>");
                    section.text += spelling;
                    section.references.push_back({std::move(spelling), referenceOffset, sourceOffset() - referenceOffset});
                } else {
                    character(section.text, false);
                }
            }
            expect("</");
            expect(section.kind);
            skipSpace();
            expect(">");
            const auto first = section.text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                section.text.clear();
            } else {
                const auto last = section.text.find_last_not_of(" \t\r\n");
                section.text = section.text.substr(first, last - first + 1);
            }
            sections.push_back(std::move(section));
            skipSpace();
        }
        if (sections.empty())
            fail("expected a documentation section");
        return sections;
    }

private:
    std::size_t sourceOffset() const
    {
        return sourceOffsets_.at(position_);
    }

    [[noreturn]] void fail(const std::string& message) const
    {
        throw Diagnostic(message, sourceOffset());
    }

    bool peek(std::string_view value) const
    {
        return text_.substr(position_).starts_with(value);
    }

    bool take(std::string_view value)
    {
        if (!peek(value))
            return false;
        position_ += value.size();
        return true;
    }

    void expect(std::string_view value)
    {
        if (!take(value))
            fail("expected '" + std::string(value) + "' in documentation markup");
    }

    void skipSpace()
    {
        while (position_ < text_.size() && space(text_[position_]))
            ++position_;
    }

    std::string identifier()
    {
        const auto start = position_;
        while (position_ < text_.size() && text_[position_] >= 'a' && text_[position_] <= 'z')
            ++position_;
        if (start == position_)
            fail("expected a documentation element name");
        return std::string(text_.substr(start, position_ - start));
    }

    std::string attribute(std::string_view name)
    {
        const auto start = position_;
        skipSpace();
        if (position_ == start)
            fail("expected whitespace before a documentation attribute");
        expect(name);
        skipSpace();
        expect("=");
        skipSpace();
        if (position_ == text_.size() || (text_[position_] != '\'' && text_[position_] != '"'))
            fail("expected a quoted documentation attribute");
        const auto quote = text_[position_++];
        std::string value;
        while (position_ < text_.size() && text_[position_] != quote)
            character(value, true);
        if (position_ == text_.size())
            fail("unclosed documentation attribute");
        ++position_;
        if (value.empty())
            fail("empty documentation attribute");
        return value;
    }

    void character(std::string& output, bool attributeValue)
    {
        if (position_ == text_.size() || peek("<") || (!attributeValue && peek("]]>")))
            fail("unexpected documentation markup");
        if (take("&")) {
            static constexpr std::array<std::pair<std::string_view, char>, 5> entities{{
                std::pair<std::string_view, char>{"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'},
                {"quot;", '"'}, {"apos;", '\''}
            }};
            for (const auto& [entity, decoded] : entities) {
                if (take(entity)) {
                    output += decoded;
                    return;
                }
            }
            if (take("#")) {
                numericEntity(output);
                return;
            }
            fail("unsupported documentation entity");
        }

        const auto byte = static_cast<unsigned char>(text_[position_]);
        if (byte < 0x80) {
            if (!xmlCharacter(byte))
                fail("invalid control character in documentation");
            output += text_[position_++];
            return;
        }
        const auto bytes = utf8Length();
        output.append(text_.substr(position_, bytes));
        position_ += bytes;
    }

    std::size_t utf8Length() const
    {
        const auto first = static_cast<unsigned char>(text_[position_]);
        std::size_t count = 0;
        std::uint32_t scalar = 0;
        std::uint32_t minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) {
            count = 2;
            scalar = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            count = 3;
            scalar = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            count = 4;
            scalar = first & 0x07;
            minimum = 0x10000;
        } else {
            fail("invalid UTF-8 in documentation");
        }
        if (count > text_.size() - position_)
            fail("truncated UTF-8 in documentation");
        for (std::size_t index = 1; index < count; ++index) {
            const auto byte = static_cast<unsigned char>(text_[position_ + index]);
            if ((byte & 0xc0) != 0x80)
                fail("invalid UTF-8 continuation in documentation");
            scalar = (scalar << 6) | (byte & 0x3f);
        }
        if (scalar < minimum || !xmlCharacter(scalar))
            fail("invalid XML character in documentation");
        return count;
    }

    void numericEntity(std::string& output)
    {
        const int radix = take("x") ? 16 : 10;
        const auto* begin = text_.data() + position_;
        const auto* end = text_.data() + text_.size();
        std::uint32_t scalar = 0;
        const auto result = std::from_chars(begin, end, scalar, radix);
        if (result.ec != std::errc{} || result.ptr == end || *result.ptr != ';' || !xmlCharacter(scalar))
            fail("invalid numeric documentation entity");
        position_ = static_cast<std::size_t>(result.ptr - text_.data()) + 1;

        if (scalar < 0x80) {
            output += static_cast<char>(scalar);
            return;
        }
        if (scalar < 0x800) {
            output += static_cast<char>(0xc0 | (scalar >> 6));
        } else if (scalar < 0x10000) {
            output += static_cast<char>(0xe0 | (scalar >> 12));
            output += static_cast<char>(0x80 | ((scalar >> 6) & 0x3f));
        } else {
            output += static_cast<char>(0xf0 | (scalar >> 18));
            output += static_cast<char>(0x80 | ((scalar >> 12) & 0x3f));
            output += static_cast<char>(0x80 | ((scalar >> 6) & 0x3f));
        }
        output += static_cast<char>(0x80 | (scalar & 0x3f));
    }

    std::string_view text_;
    const std::vector<std::size_t>& sourceOffsets_;
    std::size_t position_ = 0;
};

}

std::vector<DocumentationSection> parseDocumentationMarkup(
    std::string_view text, const std::vector<std::size_t>& sourceOffsets)
{
    return MarkupParser(text, sourceOffsets).parse();
}

}
