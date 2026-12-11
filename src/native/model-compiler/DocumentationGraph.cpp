// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "CheckedProgram.hpp"
#include "DocumentationMarkup.hpp"
#include "DocumentationTarget.hpp"

#include <algorithm>
#include <iterator>
#include <pipelang/model/result.hpp>
#include <string_view>
#include <tuple>

namespace pipelang::models {
namespace {

using Json = nlohmann::json;
using Origin = std::pair<std::string, std::string>;
using Anchor = std::tuple<std::string, std::string, std::size_t>;

// Each row must fit in the standalone SDK's bounded owned-value query.
constexpr std::size_t maximumSymbolBytes = 128U << 10;

struct DocumentationSource {
    explicit DocumentationSource(const ModuleSource& fragment)
        : fragment(fragment), imports(parseModuleHeader(fragment.source).imports)
    {
        auto lexical = native::lex(fragment.source, native::NumericSyntax::Binary64,
                                   resourceBudget().tokens, true);
        if (lexical.failure)
            throw Diagnostic(lexical.failure->message, lexical.failure->start);
        const auto source = std::string_view(fragment.source);
        for (auto comment : lexical.documentation) {
            const auto previousLine = comment.start == 0 ? std::string_view::npos
                : source.rfind('\n', comment.start - 1);
            const auto start = previousLine == std::string_view::npos ? 0 : previousLine + 1;
            if (source.substr(start, comment.start - start).find_first_not_of(" \t") == std::string_view::npos)
                comments.push_back(comment);
        }
    }

    std::vector<DocumentationSection> documentation(std::size_t start) const
    {
        const auto source = std::string_view(fragment.source);
        const auto adjacent = [&](std::size_t above, std::size_t below) {
            const auto gap = source.substr(above, below - above);
            return gap.find_first_not_of(" \t\r\n") == std::string_view::npos &&
                   std::count(gap.begin(), gap.end(), '\n') == 1;
        };

        auto last = std::lower_bound(comments.begin(), comments.end(), start,
            [](const native::CommentSpan& comment, std::size_t offset) { return comment.start < offset; });
        if (last == comments.begin() || !adjacent(std::prev(last)->end, start))
            return {};

        auto first = std::prev(last);
        while (first != comments.begin() && adjacent(std::prev(first)->end, first->start))
            --first;

        std::string xml;
        std::vector<std::size_t> offsets;
        for (auto line = first; line != last; ++line) {
            auto begin = line->start + 3;
            if (begin < line->end && source[begin] == ' ')
                ++begin;
            const auto end = begin < line->end && source[line->end - 1] == '\r' ? line->end - 1 : line->end;
            xml.append(source.substr(begin, end - begin));
            for (auto offset = begin; offset < end; ++offset)
                offsets.push_back(offset);
            xml += '\n';
            offsets.push_back(end);
        }
        offsets.push_back(std::prev(last)->end);
        return parseDocumentationMarkup(xml, offsets);
    }

    const ModuleSource& fragment;
    std::vector<std::string> imports;
    std::vector<native::CommentSpan> comments;
};

struct DocumentationSymbol {
    std::string qualifiedName;
    std::string kind;
    std::string owner;
    std::string type;
    std::vector<std::string> typeParameters = {};
    std::vector<std::pair<std::string, std::string>> parameters = {};
    bool callable = false;
    bool visible = true;
    bool protectedMember = false;
    std::size_t start = 0;
    std::size_t name = 0;
    std::size_t end = 0;
    std::set<std::string> checkedIdentities = {};
};

class DocumentationOutputBudgetExceeded final : public std::runtime_error {
public:
    DocumentationOutputBudgetExceeded()
        : std::runtime_error("documentation output_bytes resource budget exceeded; configure output_bytes")
    {
    }
};

class DocumentationSymbolBudgetExceeded final : public std::exception {};

std::string genericSuffix(const std::vector<std::string>& parameters)
{
    if (parameters.empty())
        return {};

    std::string suffix = "<";
    for (const auto& parameter : parameters) {
        if (suffix.size() != 1)
            suffix += ',';
        suffix += parameter;
    }
    return suffix + '>';
}

std::string signature(const DocumentationSymbol& symbol)
{
    auto result = symbol.qualifiedName + genericSuffix(symbol.typeParameters);
    if (!symbol.callable)
        return result;

    result += '(';
    bool first = true;
    for (const auto& [name, type] : symbol.parameters) {
        if (!first)
            result += ',';
        first = false;
        result += type;
    }
    return result + ')';
}

class DocumentationGraph final {
public:
    DocumentationGraph(const std::vector<ModuleSource>& fragments, const std::vector<std::string>& selection)
        : selection_(selection.begin(), selection.end())
    {
        if (selection_.size() != selection.size())
            throw Diagnostic("documentation selection must contain unique qualified types", 0);
        for (const auto& fragment : fragments)
            fragments_.emplace(Origin{fragment.name, fragment.path}, &fragment);
    }

    void indexLinked(const Program& linked)
    {
        for (const auto& declaration : linked.declarations) {
            if (!declaration.generatedJsonImports.empty() || !declaration.endOffset)
                continue;

            const Origin origin{declaration.module, declaration.originPath};
            // Requests with one fragment per module may omit its path. The linker supplies it.
            const auto fragment = fragments_.find(origin);
            const auto fallback = fragments_.find({declaration.module, {}});
            if (fragment == fragments_.end() && fallback == fragments_.end())
                continue;
            if (!sources_.contains(origin))
                sources_.try_emplace(origin, *(fragment != fragments_.end() ? fragment : fallback)->second);

            DocumentationSymbol nominal{declaration.sourceName, declaration.kind, {}, declaration.sourceName};
            nominal.typeParameters = declaration.typeParameters;
            nominal.start = declaration.startOffset;
            nominal.name = declaration.nameOffset;
            nominal.end = declaration.endOffset;
            const auto id = declaration.sourceName;
            nominal.checkedIdentities.insert(id);
            add(origin, std::move(nominal));

            for (const auto& field : declaration.fields)
                addField(origin, id, field, "field");
            for (const auto& field : declaration.constants)
                addField(origin, id, field, "constant");
            for (std::size_t index = 0; index < declaration.values.size(); ++index) {
                const auto& value = declaration.values[index];
                const auto offset = declaration.enumValueOffsets.at(index);
                DocumentationSymbol member{id + '.' + value, "enum_member", id, id};
                member.start = offset;
                member.name = offset;
                member.end = offset + value.size();
                add(origin, std::move(member));
            }
            for (const auto& method : declaration.methods) {
                DocumentationSymbol member{id + '.' + (method.constructor ? id.substr(id.rfind('.') + 1) : method.name),
                    method.constructor ? "constructor" : "method", id, method.result.displayText()};
                member.typeParameters = method.typeParameters;
                member.callable = true;
                member.visible = method.visible;
                member.protectedMember = method.protectedMember;
                member.start = method.offset;
                member.name = method.nameOffset;
                member.end = method.endOffset;
                for (const auto& parameter : method.parameters)
                    member.parameters.emplace_back(parameter.name, parameter.type.displayText());
                add(origin, std::move(member));
            }
        }
    }

    void attachCheckedIdentities(const Program& checked)
    {
        std::map<std::string, const Declaration*> declarations;
        for (const auto& declaration : checked.declarations)
            declarations.emplace(declaration.name, &declaration);

        for (const auto& declaration : checked.declarations) {
            if (!declaration.ancestors.empty() && entries_.contains(declaration.sourceName)) {
                auto& parents = ancestors_[declaration.sourceName];
                if (parents.empty()) {
                    for (const auto& parent : declaration.ancestors)
                        parents.push_back(declarations.at(parent)->sourceName);
                }
            }
            for (const auto& method : declaration.methods) {
                if (method.endOffset == 0 || method.identity.empty() ||
                    !declaration.generatedJsonImports.empty())
                    continue;
                const auto& authored = method.sourceInterfaceOwner.empty()
                    ? declaration : *declarations.at(method.sourceInterfaceOwner);
                const Anchor anchor{authored.module, authored.originPath, method.nameOffset};
                const auto found = anchors_.find(anchor);
                if (found == anchors_.end())
                    continue;

                entries_.at(found->second).symbol.checkedIdentities.insert(method.identity);
                if (declaration.sourceInterface) {
                    const auto name = declaration.sourceName + '.' + method.name;
                    interfaceMembers_[name].push_back(found->second);
                }
            }
        }
    }

    Json publish(const std::string& entryModule, bool allowMissingDocumentation)
    {
        for (const auto& type : selection_) {
            const auto found = entries_.find(type);
            if (found == entries_.end() || !found->second.symbol.owner.empty())
                throw Diagnostic("unknown documentation surface type '" + type + "'", 0);
        }

        Json rows = Json::array();
        for (const auto& [identity, entry] : entries_) {
            const auto& symbol = entry.symbol;
            const auto& owner = symbol.owner.empty() ? identity : symbol.owner;
            if (!selection_.empty() && (!symbol.visible || !selection_.contains(owner)))
                continue;

            const auto& source = sources_.at(entry.origin);
            const auto separator = symbol.qualifiedName.rfind('.');
            const auto nameLength = separator == std::string::npos ? symbol.qualifiedName.size()
                : symbol.qualifiedName.size() - separator - 1;
            Json row{{"id", identity}, {"kind", symbol.kind}, {"owner", symbol.owner},
                     {"qualified_signature", signature(symbol)}, {"type", symbol.type},
                     {"type_parameters", symbol.typeParameters}, {"checked_identities", symbol.checkedIdentities},
                     {"path", entry.origin.second}, {"module", entry.origin.first},
                     {"offset", symbol.start}, {"length", symbol.end - symbol.start},
                     {"name_offset", symbol.name}, {"name_length", nameLength}, {"parameters", Json::array()},
                     {"documentation", Json::array()}, {"references", Json::array()}};
            for (const auto& [name, type] : symbol.parameters)
                row["parameters"].push_back({{"name", name}, {"type", type}});
            symbolBytes_ = serializedBytes(row);
            bool symbolTooLarge = symbolBytes_ > maximumSymbolBytes;
            try {
                if (!symbolTooLarge)
                    addDocumentation(row, entry, source);
            } catch (const DocumentationSymbolBudgetExceeded&) {
                symbolTooLarge = true;
            } catch (const Diagnostic& diagnostic) {
                appendDiagnostic("PLDOC001", diagnostic.what(), entry.origin, diagnostic.offset);
            }

            if (symbolTooLarge) {
                const std::string message = "documentation symbol exceeds the 128 KiB query limit";
                if (!allowMissingDocumentation) {
                    Diagnostic diagnostic(message, symbol.start);
                    diagnostic.module = entry.origin.first;
                    diagnostic.path = entry.origin.second;
                    throw diagnostic;
                }

                row["documentation"] = Json::array();
                row["references"] = Json::array();
                appendDiagnostic("PLDOC006", message, entry.origin, symbol.start);
            }
            charge(row);
            rows.push_back(std::move(row));
        }
        return {{"protocol", "pipelang.documentation-graph.v1"}, {"entry", entryModule},
                {"selection", selection_}, {"complete", diagnostics_.empty()},
                {"symbols", std::move(rows)}, {"diagnostics", std::move(diagnostics_)}};
    }

private:
    struct Entry {
        Origin origin;
        DocumentationSymbol symbol;
    };

    void add(const Origin& origin, DocumentationSymbol symbol)
    {
        const auto identity = symbol.owner.empty() ? symbol.qualifiedName : signature(symbol);
        auto [entry, inserted] = entries_.try_emplace(identity, Entry{origin, std::move(symbol)});
        if (!inserted)
            return;

        const auto& added = entry->second.symbol;
        anchors_.emplace(Anchor{origin.first, origin.second, added.name}, identity);
        names_[added.qualifiedName].push_back(identity);
    }

    void addField(const Origin& origin, const std::string& owner, const Field& field, const std::string& kind)
    {
        DocumentationSymbol member{owner + '.' + field.name, kind, owner, field.type.displayText()};
        member.visible = field.visible;
        member.protectedMember = field.protectedMember;
        member.start = field.offset;
        member.name = field.nameOffset;
        member.end = field.endOffset;
        add(origin, std::move(member));
    }

    static std::size_t serializedBytes(const Json& value)
    {
        return value.dump(-1, ' ', false, Json::error_handler_t::replace).size();
    }

    void charge(const Json& value)
    {
        const auto bytes = serializedBytes(value) + 1;
        if (budgetExceeded(outputBytes_, bytes, resourceBudget().outputBytes))
            throw DocumentationOutputBudgetExceeded();
        outputBytes_ += bytes;
    }

    void appendSymbolContent(Json& items, Json item)
    {
        const auto bytes = serializedBytes(item) + (items.empty() ? 0 : 1);
        if (budgetExceeded(symbolBytes_, bytes, maximumSymbolBytes))
            throw DocumentationSymbolBudgetExceeded();

        symbolBytes_ += bytes;
        items.push_back(std::move(item));
    }

    void appendDiagnostic(const std::string& code, const std::string& message, const Origin& origin,
                          std::size_t offset)
    {
        Json row{{"code", code}, {"message", message}, {"module", origin.first},
                 {"path", origin.second}, {"offset", offset}};
        charge(row);
        diagnostics_.push_back(std::move(row));
    }

    std::vector<std::string> visibleTypes(const DocumentationSource& source, const std::string& name) const
    {
        const auto nominal = [&](const std::string& identity) {
            const auto found = entries_.find(identity);
            return found != entries_.end() && found->second.symbol.owner.empty();
        };
        const auto local = source.fragment.name + '.' + name;
        if (nominal(local))
            return {local};

        std::vector<std::string> imported;
        for (const auto& dependency : source.imports) {
            const auto candidate = dependency + '.' + name;
            if (nominal(candidate))
                imported.push_back(candidate);
        }
        if (!imported.empty())
            return imported;

        if (!nominal(name))
            return {};
        const auto& module = entries_.at(name).origin.first;
        if (module != source.fragment.name &&
            std::find(source.imports.begin(), source.imports.end(), module) == source.imports.end())
            return {};
        return {name};
    }

    bool qualifyType(Type& type, const DocumentationSource& source,
                     const std::set<std::string>& typeParameters) const
    {
        if (!typeParameters.contains(type.name)) {
            auto names = visibleTypes(source, type.name);
            if (names.size() > 1)
                return false;
            if (!names.empty())
                type.sourceName = std::move(names.front());
        }

        for (auto& argument : type.arguments) {
            if (!qualifyType(argument, source, typeParameters))
                return false;
        }
        return true;
    }

    std::vector<std::string> members(const std::string& owner, const std::string& name,
                                    const std::string& caller) const
    {
        const auto interface = interfaceMembers_.find(owner + '.' + name);
        if (interface != interfaceMembers_.end())
            return interface->second;

        std::vector<std::string> candidates;
        std::set<std::string> slots;
        const auto callerAncestors = ancestors_.find(caller);
        const auto collect = [&](const std::string& type) {
            const auto found = names_.find(type + '.' + name);
            if (found == names_.end())
                return;
            for (const auto& identity : found->second) {
                const auto& symbol = entries_.at(identity).symbol;
                if (symbol.owner != type || (type != owner && symbol.kind == "constructor"))
                    continue;
                const bool accessible = symbol.visible || type == caller ||
                    (symbol.protectedMember && callerAncestors != ancestors_.end() &&
                     std::find(callerAncestors->second.begin(), callerAncestors->second.end(), type) !=
                         callerAncestors->second.end());
                if (accessible && slots.insert(identity.substr(type.size() + 1)).second)
                    candidates.push_back(identity);
            }
        };
        collect(owner);
        if (const auto parents = ancestors_.find(owner); parents != ancestors_.end()) {
            for (const auto& parent : parents->second)
                collect(parent);
        }
        return candidates;
    }

    struct Resolution {
        std::vector<std::string> matches;
        bool ambiguousType = false;
    };

    Resolution resolve(const DocumentationSymbol& symbol, const DocumentationSource& source,
                       const DocumentationReference& reference) const
    {
        const auto target = parseDocumentationTarget(reference.spelling);
        const auto caller = symbol.owner.empty() ? symbol.qualifiedName : symbol.owner;
        std::vector<std::string> candidates;
        const auto separator = target.name.rfind('.');
        if (separator == std::string::npos)
            candidates = members(caller, target.name, caller);

        if (candidates.empty() && !target.parameters) {
            candidates = visibleTypes(source, target.name);
            if (candidates.size() > 1)
                return {{}, true};
        }
        if (candidates.empty() && separator != std::string::npos) {
            const auto owners = visibleTypes(source, target.name.substr(0, separator));
            if (owners.size() > 1)
                return {{}, true};
            if (!owners.empty())
                candidates = members(owners.front(), target.name.substr(separator + 1), caller);
        }

        Resolution result;
        for (const auto& identity : candidates) {
            const auto& candidate = entries_.at(identity).symbol;
            if (!target.typeParameters.empty() && candidate.typeParameters != target.typeParameters)
                continue;
            if (target.parameters) {
                if (!candidate.callable || candidate.parameters.size() != target.parameters->size())
                    continue;

                std::set<std::string> parameters(candidate.typeParameters.begin(), candidate.typeParameters.end());
                parameters.insert(symbol.typeParameters.begin(), symbol.typeParameters.end());
                auto supplied = *target.parameters;
                for (auto& type : supplied) {
                    if (!qualifyType(type, source, parameters))
                        return {{}, true};
                }
                const auto matches = std::equal(candidate.parameters.begin(), candidate.parameters.end(),
                    supplied.begin(), [](const auto& expected, const Type& suppliedType) {
                        return suppliedType.displayText() == expected.second;
                    });
                if (!matches)
                    continue;
            }
            result.matches.push_back(identity);
        }
        return result;
    }

    void addReference(Json& row, const Entry& entry, const DocumentationSource& source,
                      const DocumentationReference& reference, std::size_t section)
    {
        Resolution resolution;
        std::string status;
        try {
            resolution = resolve(entry.symbol, source, reference);
        } catch (const Diagnostic& diagnostic) {
            status = "invalid";
            appendDiagnostic("PLDOC005", diagnostic.what(), entry.origin, reference.offset);
        }
        const auto& candidates = resolution.matches;
        if (status.empty()) {
            if (resolution.ambiguousType || candidates.size() > 1) {
                status = "ambiguous";
                appendDiagnostic("PLDOC004", "ambiguous documentation reference '" + reference.spelling + "'",
                                 entry.origin, reference.offset);
            } else if (candidates.empty()) {
                status = "unresolved";
                appendDiagnostic("PLDOC003", "unresolved documentation reference '" + reference.spelling + "'",
                                 entry.origin, reference.offset);
            } else {
                const auto& candidate = entries_.at(candidates.front()).symbol;
                const auto& owner = candidate.owner.empty() ? candidates.front() : candidate.owner;
                status = selection_.empty() || (candidate.visible && selection_.contains(owner))
                    ? "resolved" : "outside_surface";
            }
        }

        Json edge{{"spelling", reference.spelling}, {"section", section},
                  {"offset", reference.offset}, {"length", reference.length}, {"status", status}, {"target", ""}};
        if (status == "resolved")
            edge["target"] = candidates.front();
        appendSymbolContent(row["references"], std::move(edge));
    }

    void addDocumentation(Json& row, const Entry& entry, const DocumentationSource& source)
    {
        std::set<std::pair<std::string, std::string>> documented;
        const auto sections = source.documentation(entry.symbol.start);
        for (const auto& section : sections) {
            const auto& symbol = entry.symbol;
            bool valid = documented.emplace(section.kind, section.name).second;
            if (section.kind == "param") {
                valid = valid && std::any_of(symbol.parameters.begin(), symbol.parameters.end(),
                    [&](const auto& parameter) { return parameter.first == section.name; });
            } else if (section.kind == "typeparam") {
                valid = valid && std::find(symbol.typeParameters.begin(), symbol.typeParameters.end(),
                    section.name) != symbol.typeParameters.end();
            } else if (section.kind == "returns") {
                valid = valid && symbol.callable && symbol.type != "void";
            }
            if (!valid) {
                appendDiagnostic("PLDOC002", "duplicate or inapplicable documentation section '" +
                    section.kind + (section.name.empty() ? "" : " " + section.name) + "'",
                    entry.origin, section.offset);
                continue;
            }
            if (section.text.size() > model::maximumStringBytes) {
                appendDiagnostic("PLDOC006", "documentation section exceeds the string byte limit",
                                 entry.origin, section.offset);
                continue;
            }
            const auto index = row["documentation"].size();
            Json content{{"kind", section.kind}, {"name", section.name}, {"text", section.text}};
            appendSymbolContent(row["documentation"], std::move(content));
            for (const auto& reference : section.references)
                addReference(row, entry, source, reference, index);
        }
    }

    std::map<Origin, const ModuleSource*> fragments_;
    std::map<Origin, DocumentationSource> sources_;
    std::map<std::string, Entry> entries_;
    std::map<std::string, std::vector<std::string>> names_;
    std::map<std::string, std::vector<std::string>> ancestors_;
    std::map<std::string, std::vector<std::string>> interfaceMembers_;
    std::map<Anchor, std::string> anchors_;
    std::set<std::string> selection_;
    Json diagnostics_ = Json::array();
    std::size_t outputBytes_ = 0;
    std::size_t symbolBytes_ = 0;
};

}

CheckedProgram CheckedProgram::documentedProject(const std::vector<ModuleSource>& modules,
                                                const std::string& entry,
                                                const std::vector<std::string>& selectedTypes,
                                                Json& documentation,
                                                bool allowMissingDocumentation)
{
    DocumentationGraph graph(modules, selectedTypes);
    auto checked = project(modules, entry, false, true,
        [&](const Program& linked) { graph.indexLinked(linked); });
    graph.attachCheckedIdentities(checked.definition());
    try {
        documentation = graph.publish(entry, allowMissingDocumentation);
    } catch (const DocumentationOutputBudgetExceeded&) {
        if (!allowMissingDocumentation)
            throw;

        documentation = nullptr;
    }
    return checked;
}

Json documentProjectModules(const std::vector<ModuleSource>& modules, const std::string& entry,
                            const std::vector<std::string>& selectedTypes)
{
    Json documentation;
    CheckedProgram::documentedProject(modules, entry, selectedTypes, documentation);
    return documentation;
}

}
