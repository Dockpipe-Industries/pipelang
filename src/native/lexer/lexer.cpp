#include "lexer.hpp"

#include <string_view>
#include <algorithm>
#include <limits>
#include <utility>

namespace pipelang::native {
namespace {

bool isSpace(unsigned char character) {
    // Match unicode.IsSpace(rune(byte)), without decoding source UTF-8.
    return (character >= 9 && character <= 13) || character == 32 ||
           character == 0x85 || character == 0xa0;
}

bool isDigit(unsigned char character) {
    return character >= '0' && character <= '9';
}

bool isHexDigit(unsigned char character) {
    return isDigit(character) || (character >= 'a' && character <= 'f') ||
           (character >= 'A' && character <= 'F');
}

bool isIdentifierStart(unsigned char character) {

    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || character == '_';
}

std::string identifierKind(std::string_view literal) {
    if (literal == "Interface")
        return "interface";
    if (literal == "Class")
        return "class";
    if (literal == "Struct")
        return "struct";
    if (literal == "public" || literal == "private")
        return std::string(literal);
    if (literal == "true" || literal == "false")
        return "boolean";
    return "identifier";
}

std::string quotedByte(unsigned char character) {
    switch (character) {
    case '\a':
        return "'\\a'";
    case '\b':
        return "'\\b'";
    case '\f':
        return "'\\f'";
    case '\n':
        return "'\\n'";
    case '\r':
        return "'\\r'";
    case '\t':
        return "'\\t'";
    case '\v':
        return "'\\v'";
    case '\\':
        return "'\\\\'";
    case '\'':
        return "'\\\''";
    default:
        break;
    }

    constexpr char hexadecimal[] = "0123456789abcdef";
    if (character < 32 || character == 0x7f) {
        std::string quoted = "'\\x00'";
        quoted[3] = hexadecimal[character >> 4];
        quoted[4] = hexadecimal[character & 15];
        return quoted;
    }
    if ((character >= 0x80 && character <= 0xa0) || character == 0xad) {
        std::string quoted = "'\\u0000'";
        quoted[5] = hexadecimal[character >> 4];
        quoted[6] = hexadecimal[character & 15];
        return quoted;
    }

    std::string quoted = "'";
    if (character < 0x80) {
        quoted += static_cast<char>(character);
    } else {
        quoted += static_cast<char>(0xc0 | (character >> 6));
        quoted += static_cast<char>(0x80 | (character & 0x3f));
    }
    quoted += '\'';
    return quoted;
}

std::optional<char> decodeEscape(char character) {
    // Go unquotes exactly two source bytes, so numeric/Unicode escapes fail.
    switch (character) {
    case 'a':
        return '\a';
    case 'b':
        return '\b';
    case 'f':
        return '\f';
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    case 'v':
        return '\v';
    case '\\':
        return '\\';
    case '"':
        return '"';
    default:
        return std::nullopt;
    }
}

LexResult failure(std::string code, std::string message,
                  std::size_t start, std::size_t end) {
    return {{}, LexicalFailure{std::move(code), std::move(message), start, end}};
}

}

LexResult lex(const std::string& source) {
    return lex(source, NumericSyntax::Legacy);
}

LexResult lex(const std::string& source, NumericSyntax numericSyntax) {
    return lex(source, numericSyntax, std::numeric_limits<std::size_t>::max());
}

LexResult lex(const std::string& source,
    NumericSyntax numericSyntax,
    std::size_t maximumTokens,
    bool retainDocumentation,
    LexicalExtent extent,
    StringSyntax strings) {
    if (maximumTokens == 0)
        return failure("PL1009", "token resource budget exceeded; configure tokens", 0, 0);
    LexResult result;
    result.tokens.reserve(std::min<std::size_t>(128, maximumTokens));
    std::size_t offset = 0;
    const auto append = [&](std::string kind, std::size_t start, std::size_t end) {
        result.tokens.push_back({std::move(kind), source.substr(start, end - start), start, end});
    };
    const auto startsHeader = [&](std::string_view keyword) {
        const auto remaining = std::string_view(source).substr(offset);
        if (remaining.substr(0, keyword.size()) != keyword)
            return false;

        return remaining.size() == keyword.size() ||
            (!isIdentifierStart(remaining[keyword.size()]) && !isDigit(remaining[keyword.size()]));
    };

    // Track embedded expressions iteratively. Quoted strings and comments inside
    // each expression use the ordinary scanner, including nested interpolation.
    struct Interpolation {
        std::size_t opening;
        std::size_t braces;
    };
    std::vector<Interpolation> interpolations;
    while (offset < source.size()) {
        const auto character = static_cast<unsigned char>(source[offset]);
        if (isSpace(character)) {
            ++offset;
            continue;
        }
        if (character == '/' && offset + 1 < source.size() && source[offset + 1] == '/') {
            const auto start = offset;
            offset += 2;
            while (offset < source.size() && source[offset] != '\n')
                ++offset;
            if (retainDocumentation && offset - start >= 3 && source[start + 2] == '/' &&
                (offset - start == 3 || source[start + 3] != '/'))
                result.documentation.push_back({start, offset});
            continue;
        }
        if (extent == LexicalExtent::ModuleHeader &&
            (result.tokens.empty() || result.tokens.back().kind == "semicolon") &&
            !startsHeader("module") && !startsHeader("import"))
            break;

        if (result.tokens.size() >= maximumTokens - 1)
            return failure("PL1009", "token resource budget exceeded; configure tokens", offset, offset);
        if (isIdentifierStart(character)) {
            const auto start = offset++;
            while (offset < source.size() &&
                   (isIdentifierStart(source[offset]) || isDigit(source[offset])))
                ++offset;
            append(identifierKind(std::string_view(source).substr(start, offset - start)), start, offset);
            continue;
        }
        if (isDigit(character)) {
            const auto start = offset++;
            if (numericSyntax == NumericSyntax::Binary64 && character == '0' &&
                offset < source.size() && (source[offset] == 'x' || source[offset] == 'X')) {
                ++offset;
                const auto digits = offset;
                while (offset < source.size() && isHexDigit(source[offset]))
                    ++offset;
                if (offset == digits || offset == source.size() || source[offset] != 'u')
                    return failure("PL1002", "uint32 hexadecimal literal requires digits and lowercase u suffix", start, offset);
                ++offset;
                append("uint32", start, offset);
                continue;
            }
            while (offset < source.size() && isDigit(source[offset]))
                ++offset;
            bool floatingPoint = false;
            if (offset < source.size() && source[offset] == '.') {
                floatingPoint = true;
                ++offset;
                if (offset == source.size() || !isDigit(source[offset]))
                    return failure("PL1002", "invalid float literal", start, offset);
                while (offset < source.size() && isDigit(source[offset]))
                    ++offset;
            }
            if (numericSyntax == NumericSyntax::Binary64 && offset < source.size() &&
                (source[offset] == 'e' || source[offset] == 'E')) {
                floatingPoint = true;
                ++offset;
                if (offset < source.size() && (source[offset] == '+' || source[offset] == '-'))
                    ++offset;
                if (offset == source.size() || !isDigit(source[offset]))
                    return failure("PL1002", "invalid float exponent", start, offset);
                while (offset < source.size() && isDigit(source[offset]))
                    ++offset;
            }
            if (numericSyntax == NumericSyntax::Binary64 && offset < source.size() && source[offset] == 'u') {
                if (floatingPoint)
                    return failure("PL1002", "uint32 literal cannot contain a fraction or exponent", start, offset + 1);
                ++offset;
                append("uint32", start, offset);
            } else if (numericSyntax == NumericSyntax::Binary64 && offset < source.size() && source[offset] == 'f') {
                ++offset;
                append("float32", start, offset);
            } else {
                append(floatingPoint ? "float" : "integer", start, offset);
            }
            continue;
        }
        const bool resume = character == '}' && !interpolations.empty() && interpolations.back().braces == 0;
        if (character == '"' || resume) {
            if (resume)
                interpolations.pop_back();
            const auto start = offset++;
            std::string decoded;
            bool embedded = false;
            bool terminated = false;
            while (offset < source.size()) {
                if (source[offset] == '"') {
                    ++offset;
                    terminated = true;
                    break;
                }
                if (strings == StringSyntax::Interpolated && source[offset] == '$' &&
                    offset + 1 < source.size() && source[offset + 1] == '{') {
                    if (interpolations.size() >= 96)
                        return failure("PL1009", "interpolation nesting limit exceeded", offset, offset + 2);
                    interpolations.push_back({offset, 0});
                    offset += 2;
                    embedded = true;
                    terminated = true;
                    break;
                }
                if (source[offset] == '\\') {
                    if (strings == StringSyntax::Interpolated && offset + 2 < source.size() &&
                        source[offset + 1] == '$' && source[offset + 2] == '{') {
                        decoded += '$';
                        offset += 2;
                        continue;
                    }
                    if (offset + 1 == source.size())
                        return failure("PL1004", "unterminated escape sequence", start, source.size());
                    const auto escaped = decodeEscape(source[offset + 1]);
                    if (!escaped)
                        return failure("PL1003", "invalid escape sequence", offset, offset + 2);
                    decoded += *escaped;
                    offset += 2;
                    continue;
                }
                decoded += source[offset++];
            }
            if (!terminated) {
                if (!interpolations.empty())
                    return failure("PL1004", "unterminated interpolation", interpolations.back().opening, source.size());
                return failure("PL1004", "unterminated string literal", start, source.size());
            }
            const char* kind = resume ? "text_tail" : "text";
            if (embedded)
                kind = resume ? "text_middle" : "text_head";
            result.tokens.push_back({kind, std::move(decoded), start, offset});
            continue;
        }

        const auto start = offset;
        std::string kind;
        if (!interpolations.empty()) {
            if (character == '{')
                ++interpolations.back().braces;
            else if (character == '}')
                --interpolations.back().braces;
        }
        switch (character) {
        case '{':
            kind = "lbrace";
            break;
        case '}':
            kind = "rbrace";
            break;
        case '(':
            kind = "lparen";
            break;
        case ')':
            kind = "rparen";
            break;
        case '[':
            kind = "lbracket";
            break;
        case ']':
            kind = "rbracket";
            break;
        case ':':
            kind = "colon";
            break;
        case ';':
            kind = "semicolon";
            break;
        case ',':
            kind = "comma";
            break;
        case '.':
            kind = "dot";
            break;
        case '?':
            kind = "question";
            break;
        case '+':
            kind = "plus";
            break;
        case '-':
            kind = "minus";
            break;
        case '*':
            kind = "star";
            break;
        case '/':
            kind = "slash";
            break;
        case '&':
            if (numericSyntax == NumericSyntax::Binary64)
                kind = "bit_and";
            break;
        case '|':
            if (numericSyntax == NumericSyntax::Binary64)
                kind = "bit_or";
            break;
        case '^':
            if (numericSyntax == NumericSyntax::Binary64)
                kind = "bit_xor";
            break;
        case '~':
            if (numericSyntax == NumericSyntax::Binary64)
                kind = "bit_not";
            break;
        case '%':
            if (numericSyntax == NumericSyntax::Binary64)
                kind = "percent";
            break;
        case '=':
            kind = "assign";
            break;
        case '!':
            kind = "bang";
            break;
        case '<':
            kind = "less";
            break;
        case '>':
            kind = "greater";
            break;
        default:
            break;
        }
        if (offset + 1 < source.size()) {
            const auto pair = std::string_view(source).substr(offset, 2);
            if (pair == "=>")
                kind = "arrow";
            else if (pair == "==")
                kind = "equal";
            else if (pair == "!=")
                kind = "not_equal";
            else if (pair == "<=")
                kind = "less_equal";
            else if (pair == ">=")
                kind = "greater_equal";
            else if (pair == "&&")
                kind = "and";
            else if (pair == "||")
                kind = "or";
            if (pair == "=>" || pair == "==" || pair == "!=" || pair == "<=" ||
                pair == ">=" || pair == "&&" || pair == "||")
                ++offset;
        }
        if (kind.empty())
            return failure("PL1001", "unexpected character " + quotedByte(character), start, start + 1);
        ++offset;
        append(std::move(kind), start, offset);
    }
    if (!interpolations.empty())
        return failure("PL1004", "unterminated interpolation", interpolations.back().opening, source.size());
    result.tokens.push_back({"eof", "", source.size(), source.size()});
    return result;
}

}
