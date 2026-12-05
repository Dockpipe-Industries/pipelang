// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedChildCleanup.hpp"

#include <compare>
#include <iterator>
#include <limits>

namespace pipelang::models {
namespace {

enum class Flow { Next, Return, Throw, Break, Continue };
enum class ValueKind { Unknown, Boolean, Outcome, Started, Rejected, Handle, StopResult };
constexpr auto noSite = std::numeric_limits<std::size_t>::max();

struct Value {
    ValueKind kind = ValueKind::Unknown;
    std::size_t site = noSite;
    std::string_view text;
    std::set<std::size_t> inspectedStops = {};
    auto operator<=>(const Value&) const = default;
};

struct State {
    std::map<std::string, Value> locals;
    std::set<std::size_t> live;
    std::set<std::size_t> needsStop;
    std::map<std::size_t, std::optional<std::size_t>> needsOutcome;
    Flow flow = Flow::Next;
    std::size_t exit = 0;
    auto operator<=>(const State&) const = default;
};

struct Evaluation {
    State state;
    Value value;
};

using Paths = std::vector<State>;
using Evaluations = std::vector<Evaluation>;
using Statements = std::vector<Statement>;

template<class Item>
void append(std::vector<Item>& target, std::vector<Item> values)
{
    target.insert(target.end(), std::make_move_iterator(values.begin()), std::make_move_iterator(values.end()));
}

bool hasLifecycle(const Expr& expression)
{
    if (!expression)
        return false;
    if (expression->resolution == "process_start" || expression->resolution == "process_stop")
        return true;
    for (const auto& child : expression->children) {
        if (hasLifecycle(child))
            return true;
    }
    return false;
}

bool hasLifecycle(const Statements& statements)
{
    for (const auto& statement : statements) {
        if (hasLifecycle(statement.expression) || hasLifecycle(statement.target) ||
            hasLifecycle(statement.body) || hasLifecycle(statement.alternative) || hasLifecycle(statement.cleanup) ||
            hasLifecycle(statement.initialization) || hasLifecycle(statement.iteration))
            return true;
    }
    return false;
}

Value boolean(bool value)
{
    return {ValueKind::Boolean, noSite, value ? "true" : "false"};
}

bool possible(const Value& value, bool truth)
{
    return value.kind != ValueKind::Boolean || value.text == boolean(truth).text;
}

void observe(State& state, const Value& value)
{
    if (value.kind == ValueKind::StopResult || value.kind == ValueKind::Outcome)
        state.needsOutcome.erase(value.site);
    for (const auto site : value.inspectedStops)
        state.needsOutcome.erase(site);
}

bool isOutcomePredicate(const Expr& expression)
{
    if (!expression)
        return false;
    const auto& node = *expression;
    if (node.resolution == "local" || node.resolution == "enum" || node.kind == "boolean" || node.kind == "integer")
        return true;
    if (node.kind == "member" || (node.kind == "unary" && node.text == "!") ||
        (node.kind == "binary" && (node.text == "==" || node.text == "!=" || node.text == "&&" || node.text == "||"))) {
        for (const auto& child : node.children) {
            if (!isOutcomePredicate(child))
                return false;
        }
        return true;
    }
    return false;
}

class CleanupCheck {
public:
    explicit CleanupCheck(const CheckedMethods& methods) : methods_(methods) {}

    std::vector<ManagedChildFinding> run(const Method& method)
    {
        if (!hasLifecycle(method.body))
            return {};

        for (const auto& path : block(method.body, {State{}})) {
            for (const auto site : path.needsStop)
                missingStop(site, path.flow == Flow::Next ? method.endOffset : path.exit);
            for (const auto& [site, launch] : path.needsOutcome)
                findings_.try_emplace({ManagedChildProblem::UncheckedStop, site}, launch);
        }

        std::vector<ManagedChildFinding> result;
        for (const auto& [identity, related] : findings_)
            result.push_back({identity.first, identity.second, related});
        return result;
    }

private:
    void charge(std::size_t offset)
    {
        if (++work_ > 100000)
            throw Diagnostic("managed child analysis work limit exceeded", offset);
    }

    void bound(std::size_t size, std::size_t offset)
    {
        if (size > 128)
            throw Diagnostic("managed child analysis path limit exceeded", offset);
    }

    void missingStop(std::size_t site, std::size_t related)
    {
        auto& witness = findings_[{ManagedChildProblem::MissingStop, site}];
        if (!witness && related != site)
            witness = related;
    }

    void leaveScope(const Statements& statements, State& state)
    {
        for (const auto& statement : statements) {
            if (statement.kind == "local")
                state.locals.erase(statement.name);
        }
    }

    Paths block(const Statements& statements, Paths active, bool scoped = true)
    {
        for (const auto& statement : statements) {
            std::set<State> next;
            for (auto& state : active) {
                if (state.flow != Flow::Next) {
                    next.insert(std::move(state));
                    continue;
                }
                for (auto& path : execute(statement, std::move(state))) {
                    next.insert(std::move(path));
                    bound(next.size(), statement.offset);
                }
            }
            active.assign(next.begin(), next.end());
        }
        if (scoped) {
            for (auto& state : active)
                leaveScope(statements, state);
        }
        return active;
    }

    Paths execute(const Statement& statement, State state)
    {
        charge(statement.offset);
        const auto& kind = statement.kind;
        if (kind == "block")
            return block(statement.body, {std::move(state)});
        if (kind == "try")
            return protectedBlock(statement, std::move(state));
        if (kind == "while" || kind == "for" || kind == "foreach")
            return loop(statement, std::move(state));
        if (kind == "break" || kind == "continue") {
            state.flow = kind == "break" ? Flow::Break : Flow::Continue;
            return {std::move(state)};
        }

        Paths result;
        for (auto& evaluated : evaluate(statement.expression, std::move(state))) {
            auto& next = evaluated.state;
            if (next.flow != Flow::Next) {
                result.push_back(std::move(next));
                continue;
            }
            if (kind == "if") {
                observe(next, evaluated.value);
                if (possible(evaluated.value, true))
                    append(result, block(statement.body, {next}));
                if (possible(evaluated.value, false))
                    append(result, block(statement.alternative, {std::move(next)}));
                bound(result.size(), statement.offset);
                continue;
            }
            if (kind == "lock" || kind == "parallel_foreach") {
                // These scopes can fail before entering their body.
                auto fault = next;
                fault.flow = Flow::Throw;
                fault.exit = statement.offset;
                result.push_back(std::move(fault));
                if (kind == "parallel_foreach")
                    result.push_back(next);
                append(result, block(statement.body, {std::move(next)}));
                bound(result.size(), statement.offset);
                continue;
            }
            if (kind == "local") {
                next.locals[statement.name] = evaluated.value;
            } else if (kind == "assign" && statement.target) {
                auto target = statement.target;
                while (target->kind == "member" && !target->children.empty())
                    target = target->children.front();
                if (target->resolution == "local")
                    next.locals[target->text] = target == statement.target ? evaluated.value : Value{};
            } else if (kind == "return" || kind == "throw") {
                if (kind == "return")
                    observe(next, evaluated.value);
                next.flow = kind == "return" ? Flow::Return : Flow::Throw;
                next.exit = statement.offset;
            }
            result.push_back(std::move(next));
        }
        return result;
    }

    Paths protectedBlock(const Statement& statement, State state)
    {
        Paths result;
        for (auto& body : block(statement.body, {std::move(state)})) {
            Paths continuations;
            if (body.flow == Flow::Throw && !statement.name.empty()) {
                body.flow = Flow::Next;
                continuations = block(statement.alternative, {std::move(body)});
            } else {
                continuations.push_back(std::move(body));
            }
            for (auto& path : continuations) {
                const auto flow = path.flow;
                const auto exit = path.exit;
                path.flow = Flow::Next;
                for (auto& finished : block(statement.cleanup, {std::move(path)})) {
                    if (finished.flow == Flow::Next) {
                        finished.flow = flow;
                        finished.exit = exit;
                    }
                    result.push_back(std::move(finished));
                    bound(result.size(), statement.offset);
                }
            }
        }
        return result;
    }

    Paths loop(const Statement& statement, State state)
    {
        Paths headers = block(statement.initialization, {std::move(state)}, false);
        if (statement.kind == "foreach") {
            Paths evaluated;
            for (auto& header : headers) {
                for (auto& value : evaluate(statement.expression, std::move(header)))
                    evaluated.push_back(std::move(value.state));
            }
            headers = std::move(evaluated);
        }
        Paths exits;
        std::set<State> seen;
        while (!headers.empty()) {
            State header = std::move(headers.back());
            headers.pop_back();
            if (header.flow != Flow::Next) {
                exits.push_back(std::move(header));
                continue;
            }
            header.exit = 0;
            if (!seen.insert(header).second)
                continue;
            bound(seen.size(), statement.offset);
            auto conditions = statement.kind == "foreach" ? Evaluations{{std::move(header), {}}} :
                evaluate(statement.expression, std::move(header));
            for (auto& condition : conditions) {
                if (condition.state.flow == Flow::Next)
                    observe(condition.state, condition.value);
                if (condition.state.flow != Flow::Next || possible(condition.value, false))
                    exits.push_back(condition.state);
                if (condition.state.flow != Flow::Next || !possible(condition.value, true))
                    continue;
                for (auto& body : block(statement.body, {std::move(condition.state)})) {
                    if (body.flow == Flow::Break) {
                        body.flow = Flow::Next;
                        exits.push_back(std::move(body));
                    } else if (body.flow == Flow::Next || body.flow == Flow::Continue) {
                        body.flow = Flow::Next;
                        append(headers, block(statement.iteration, {std::move(body)}));
                    } else {
                        exits.push_back(std::move(body));
                    }
                }
                bound(exits.size() + headers.size(), statement.offset);
            }
        }
        for (auto& exit : exits)
            leaveScope(statement.initialization, exit);
        return exits;
    }

    Evaluations evaluate(const Expr& expression, State state)
    {
        if (!expression || state.flow != Flow::Next)
            return {{std::move(state), {}}};
        const auto& node = *expression;
        charge(node.offset);
        if (node.resolution == "local") {
            const auto found = state.locals.find(node.text);
            const auto value = found != state.locals.end() ? found->second : Value{};
            return {{std::move(state), value}};
        }
        if (node.kind == "boolean")
            return {{std::move(state), boolean(node.text == "true")}};
        if (node.resolution == "enum")
            return {{std::move(state), {ValueKind::Outcome, noSite, node.text}}};
        if (node.kind == "conditional" || (node.kind == "binary" && (node.text == "&&" || node.text == "||")))
            return shortCircuit(node, std::move(state));
        if (node.kind == "call")
            return call(node, std::move(state));

        Evaluations current{{std::move(state), {}}};
        for (std::size_t index = 0; index < node.children.size(); ++index) {
            Evaluations next;
            for (auto& left : current) {
                for (auto& right : evaluate(node.children[index], std::move(left.state))) {
                    if (node.kind == "binary" && index == 1 && (node.text == "==" || node.text == "!="))
                        right.value = compare(node, left.value, right.value);
                    next.push_back(std::move(right));
                }
            }
            bound(next.size(), node.offset);
            current = std::move(next);
        }
        for (auto& value : current) {
            if (node.kind == "member") {
                value.value = member(node, value.value);
            } else if (node.kind == "unary" && node.text == "!") {
                if (value.value.kind == ValueKind::Boolean)
                    value.value.text = value.value.text == "true" ? "false" : "true";
            } else if (node.kind != "binary" || (node.text != "==" && node.text != "!=")) {
                value.value = {};
            }
        }
        if (node.kind == "propagate")
            addExit(current, Flow::Return, node.offset);
        else if (node.kind == "await" || node.kind == "index" || node.resolution == "object_field")
            addExit(current, Flow::Throw, node.offset);
        return current;
    }

    Value compare(const Expression& node, const Value& left, const Value& right)
    {
        Value result;
        if (left.kind == right.kind && (left.kind == ValueKind::Outcome || left.kind == ValueKind::Boolean)) {
            if (left.text == "rejected" || right.text == "rejected") {
                if (left.text == "Started" || right.text == "Started")
                    result = boolean(node.text == "!=");
            } else if (!left.text.empty() && !right.text.empty()) {
                result = boolean((left.text == right.text) == (node.text == "=="));
            }
        }

        result.inspectedStops = left.inspectedStops;
        result.inspectedStops.insert(right.inspectedStops.begin(), right.inspectedStops.end());
        if (left.kind == ValueKind::Outcome && right.kind == ValueKind::Outcome) {
            if (left.site != noSite)
                result.inspectedStops.insert(left.site);
            if (right.site != noSite)
                result.inspectedStops.insert(right.site);
        }
        return result;
    }

    Value member(const Expression& node, const Value& receiver)
    {
        if (node.text == "handle" && receiver.kind == ValueKind::Started)
            return {ValueKind::Handle, receiver.site, {}};
        if (node.text == "outcome") {
            if (receiver.kind == ValueKind::Started)
                return {ValueKind::Outcome, noSite, "Started"};
            if (receiver.kind == ValueKind::Rejected)
                return {ValueKind::Outcome, noSite, "rejected"};
            if (receiver.kind == ValueKind::StopResult)
                return {ValueKind::Outcome, receiver.site, receiver.text};
        }
        return {};
    }

    Evaluations shortCircuit(const Expression& node, State state)
    {
        Evaluations result;
        for (auto& condition : evaluate(node.children[0], std::move(state))) {
            if (condition.state.flow != Flow::Next) {
                result.push_back(std::move(condition));
                continue;
            }
            if (node.kind == "conditional") {
                observe(condition.state, condition.value);
                if (possible(condition.value, true))
                    append(result, evaluate(node.children[1], condition.state));
                if (possible(condition.value, false))
                    append(result, evaluate(node.children[2], std::move(condition.state)));
            } else {
                const bool andOperator = node.text == "&&";
                if (possible(condition.value, !andOperator)) {
                    auto value = boolean(!andOperator);
                    value.inspectedStops = condition.value.inspectedStops;
                    result.push_back({condition.state, std::move(value)});
                }
                if (possible(condition.value, andOperator)) {
                    for (auto& right : evaluate(node.children[1], std::move(condition.state))) {
                        right.value.inspectedStops.insert(condition.value.inspectedStops.begin(),
                                                          condition.value.inspectedStops.end());
                        result.push_back(std::move(right));
                    }
                }
            }
            bound(result.size(), node.offset);
        }
        return result;
    }

    void addExit(Evaluations& evaluations, Flow flow, std::size_t offset)
    {
        const auto size = evaluations.size();
        for (std::size_t index = 0; index < size; ++index) {
            const auto& state = evaluations[index].state;
            if (state.flow != Flow::Next)
                continue;
            auto exit = state;
            exit.flow = flow;
            exit.exit = offset;
            evaluations.push_back({std::move(exit), {}});
        }
        bound(evaluations.size(), offset);
    }

    Evaluations call(const Expression& node, State state)
    {
        Evaluations arguments{{std::move(state), {}}};
        for (std::size_t index = 0; index < node.children.size(); ++index) {
            Evaluations next;
            for (auto& prior : arguments) {
                for (auto& argument : evaluate(node.children[index], std::move(prior.state))) {
                    if (index != 1)
                        argument.value = prior.value;
                    next.push_back(std::move(argument));
                }
            }
            bound(next.size(), node.offset);
            arguments = std::move(next);
        }

        const auto predicate = methods_.find(node.callable);
        if (node.resolution == "static_call" && predicate != methods_.end() && node.children.size() == 2) {
            const auto& method = *predicate->second;
            if (method.result.name == "bool" && method.parameters.size() == 1 && method.body.size() == 1 &&
                method.body.front().kind == "return" && isOutcomePredicate(method.body.front().expression)) {
                Evaluations result;
                for (auto& argument : arguments) {
                    State state = std::move(argument.state);
                    auto callerLocals = std::move(state.locals);
                    state.locals.clear();
                    state.locals.emplace(method.parameters.front().name, argument.value);
                    for (auto& resultPath : evaluate(method.body.front().expression, std::move(state))) {
                        resultPath.state.locals = callerLocals;
                        result.push_back(std::move(resultPath));
                    }
                }
                bound(result.size(), node.offset);
                return result;
            }
        }

        if (node.resolution == "process_start")
            addExit(arguments, Flow::Throw, node.offset);
        Evaluations result;
        for (auto& argument : arguments) {
            auto& next = argument.state;
            if (next.flow != Flow::Next) {
                result.push_back(std::move(argument));
                continue;
            }
            if (node.resolution == "process_start") {
                result.push_back({next, {ValueKind::Rejected, node.offset, {}}});
                if (!next.needsStop.insert(node.offset).second)
                    missingStop(node.offset, node.offset);
                next.live.insert(node.offset);
                result.push_back({std::move(next), {ValueKind::Started, node.offset, {}}});
            } else if (node.resolution == "process_stop") {
                const auto handle = argument.value;
                const auto launch = handle.kind == ValueKind::Handle ? std::optional(handle.site) : std::nullopt;
                if (!next.needsOutcome.try_emplace(node.offset, launch).second)
                    findings_.try_emplace({ManagedChildProblem::UncheckedStop, node.offset}, launch);
                if (launch && next.live.contains(*launch)) {
                    next.needsStop.erase(*launch);
                    result.push_back({next, {ValueKind::StopResult, node.offset, "Failed"}});
                    result.push_back({next, {ValueKind::StopResult, node.offset, "InvalidRequest"}});
                    next.live.erase(*launch);
                    result.push_back({next, {ValueKind::StopResult, node.offset, "Stopped"}});
                    result.push_back({std::move(next), {ValueKind::StopResult, node.offset, "ReapDeferred"}});
                } else if (launch) {
                    result.push_back({std::move(next), {ValueKind::StopResult, node.offset, "InvalidRequest"}});
                } else {
                    result.push_back({std::move(next), {ValueKind::StopResult, node.offset, {}}});
                }
            } else {
                result.push_back({std::move(next), {}});
            }
            bound(result.size(), node.offset);
        }
        if (node.resolution != "process_stop" && node.resolution != "process_start" &&
            (!node.callable.empty() || node.resolution == "host" || node.resolution == "host_sync" ||
             node.resolution == "host_sync_value" || node.resolution == "process_read_ready" ||
             node.resolution == "process_run" || node.resolution.starts_with("file_")))
            addExit(result, Flow::Throw, node.offset);
        return result;
    }

    const CheckedMethods& methods_;
    std::size_t work_ = 0;
    std::map<std::pair<ManagedChildProblem, std::size_t>, std::optional<std::size_t>> findings_;
};

}

std::vector<ManagedChildFinding> checkManagedChildCleanup(const Method& method, const CheckedMethods& methods)
{
    return CleanupCheck(methods).run(method);
}

}
