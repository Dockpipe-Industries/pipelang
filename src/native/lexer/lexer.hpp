#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace pipelang::native {

struct Token {
    std::string kind;
    std::string literal;
    std::size_t start;
    std::size_t end;

    /// Returns whether this token represents a literal or the text between interpolation fields.
    bool isTextSegment() const {
        return kind == "text" || kind == "text_head" || kind == "text_middle" || kind == "text_tail";
    }
};

struct LexicalFailure {
    std::string code;
    std::string message;
    std::size_t start;
    std::size_t end;
};

struct CommentSpan {
    std::size_t start;
    std::size_t end;
};

struct LexResult {
    std::vector<Token> tokens;
    std::optional<LexicalFailure> failure;
    std::vector<CommentSpan> documentation = {};
};

enum class NumericSyntax { Legacy, Binary64 };
enum class StringSyntax { Literal, Interpolated };
enum class LexicalExtent { EntireSource, ModuleHeader };

LexResult lex(const std::string& source);
LexResult lex(const std::string& source, NumericSyntax numericSyntax);
LexResult lex(const std::string& source,
    NumericSyntax numericSyntax,
    std::size_t maximumTokens,
    bool retainDocumentation = false,
    LexicalExtent extent = LexicalExtent::EntireSource,
    StringSyntax strings = StringSyntax::Literal);

/// Scans the selected extent of model source with interpolation enabled.
/// Returns tokens, optionally including documentation, or a lexical failure
/// for malformed input or an exhausted token budget.
inline LexResult lexModel(const std::string& source,
    std::size_t maximumTokens,
    bool retainDocumentation = false,
    LexicalExtent extent = LexicalExtent::EntireSource) {
    return lex(source, NumericSyntax::Binary64, maximumTokens, retainDocumentation, extent,
               StringSyntax::Interpolated);
}

}
