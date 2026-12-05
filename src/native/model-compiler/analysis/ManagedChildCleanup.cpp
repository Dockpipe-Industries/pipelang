// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "ManagedChildCleanup.hpp"

#include <charconv>
#include <compare>
#include <cstdint>
#include <iterator>
#include <limits>
#include <utility>

namespace pipelang::models {
namespace {

enum class Flow { Next, Return, Throw, Break, Continue };
enum class ValueKind { Unknown, Boolean, Outcome, Started, Rejected, Handle, StopResult };
struct Invocation {
    std::size_t identity;
    std::size_t offset;
    auto operator<=>(const Invocation&) const = default;
};

struct Value {
    ValueKind kind = ValueKind::Unknown;
    std::optional<Invocation> invocation;
    std::string_view text;
    std::set<Invocation> inspectedStops = {};
    std::optional<std::int64_t> integer = {};
    auto operator<=>(const Value&) const = default;
};

struct State {
    std::map<std::string, Value> locals;
    std::set<Invocation> live;
    std::set<Invocation> needsStop;
    std::map<Invocation, std::optional<std::size_t>> needsOutcome;
    std::set<std::size_t> abandonedLaunches;
    std::map<std::size_t, std::optional<std::size_t>> abandonedStops;
    Value returnValue = {};
    std::vector<Value> suspendedReturns;
    std::size_t nextIdentity = 0;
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
    return {ValueKind::Boolean, std::nullopt, value ? "true" : "false"};
}

bool possible(const Value& value, bool truth)
{
    return value.kind != ValueKind::Boolean || value.text == boolean(truth).text;
}

void observe(State& state, const Value& value)
{
    if (value.invocation && (value.kind == ValueKind::StopResult || value.kind == ValueKind::Outcome))
        state.needsOutcome.erase(*value.invocation);
    for (const auto& invocation : value.inspectedStops)
        state.needsOutcome.erase(invocation);
}

void normalizeLoopHeader(State& state)
{
    std::set<Invocation> reachable;
    const auto collect = [&](Value& value) {
        if (value.invocation)
            reachable.insert(*value.invocation);
        std::erase_if(value.inspectedStops, [&](const auto& stop) {
            return !state.needsOutcome.contains(stop);
        });
        reachable.insert(value.inspectedStops.begin(), value.inspectedStops.end());
    };
    for (auto& [name, value] : state.locals)
        collect(value);
    for (auto& value : state.suspendedReturns)
        collect(value);

    // An invocation with no remaining alias cannot be recovered by another
    // iteration. Keep its finding on the path, without growing the loop state.
    for (const auto& launch : state.needsStop) {
        if (!reachable.contains(launch))
            state.abandonedLaunches.insert(launch.offset);
    }
    for (const auto& [stop, launch] : state.needsOutcome) {
        if (!reachable.contains(stop))
            state.abandonedStops.try_emplace(stop.offset, launch);
    }

    // Canonicalize identities for the fixed point, preserving alias equality
    // and keeping all simultaneously reachable invocations distinct.
    std::map<Invocation, Invocation> identities;
    state.nextIdentity = 0;
    for (const auto& invocation : reachable)
        identities.emplace(invocation, Invocation{state.nextIdentity++, invocation.offset});
    const auto remap = [&](Value& value) {
        if (value.invocation)
            value.invocation = identities.at(*value.invocation);
        std::set<Invocation> inspected;
        for (const auto& stop : value.inspectedStops)
            inspected.insert(identities.at(stop));
        value.inspectedStops = std::move(inspected);
    };
    for (auto& [name, value] : state.locals)
        remap(value);
    for (auto& value : state.suspendedReturns)
        remap(value);

    const auto remapSet = [&](std::set<Invocation>& invocations) {
        std::set<Invocation> retained;
        for (const auto& invocation : invocations) {
            if (const auto found = identities.find(invocation); found != identities.end())
                retained.insert(found->second);
        }
        invocations = std::move(retained);
    };
    remapSet(state.live);
    remapSet(state.needsStop);
    std::map<Invocation, std::optional<std::size_t>> retainedOutcomes;
    for (const auto& [stop, launch] : state.needsOutcome) {
        if (const auto found = identities.find(stop); found != identities.end())
            retainedOutcomes.emplace(found->second, launch);
    }
    state.needsOutcome = std::move(retainedOutcomes);
}

Value integerLiteral(const Expression& node)
{
    Value value;
    if (node.resolution == "minimum_int") {
        value.integer = std::numeric_limits<std::int64_t>::min();
        return value;
    }
    const auto& text = node.kind == "uint32" ? node.resolution : node.text;
    std::int64_t number;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
    if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size())
        value.integer = number;
    return value;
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

        for (auto& path : block(method.body, {State{}})) {
            if (path.flow == Flow::Return)
                observe(path, path.returnValue);
            const auto exit = path.flow == Flow::Next ? method.endOffset : path.exit;
            for (const auto& launch : path.needsStop)
                missingStop(launch.offset, exit);
            for (const auto site : path.abandonedLaunches)
                missingStop(site, exit);
            for (const auto& [stop, launch] : path.needsOutcome)
                findings_.try_emplace({ManagedChildProblem::UncheckedStop, stop.offset}, launch);
            for (const auto& [site, launch] : path.abandonedStops)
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
                    next.returnValue = std::move(evaluated.value);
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
                if (flow == Flow::Return)
                    path.suspendedReturns.push_back(std::exchange(path.returnValue, {}));
                for (auto& finished : block(statement.cleanup, {std::move(path)})) {
                    if (finished.flow == Flow::Next) {
                        finished.flow = flow;
                        finished.exit = exit;
                        if (flow == Flow::Return)
                            finished.returnValue = std::move(finished.suspendedReturns.back());
                    }
                    if (flow == Flow::Return)
                        finished.suspendedReturns.pop_back();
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
            normalizeLoopHeader(header);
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
            return {{std::move(state), {ValueKind::Outcome, std::nullopt, node.text}}};
        if (node.resolution == "constant" && node.constantValue)
            return evaluate(node.constantValue, std::move(state));
        if (node.kind == "integer" || node.kind == "uint32" || node.resolution == "minimum_int")
            return {{std::move(state), integerLiteral(node)}};
        if (node.kind == "conditional" || (node.kind == "binary" && (node.text == "&&" || node.text == "||")))
            return shortCircuit(node, std::move(state));
        if (node.kind == "call")
            return call(node, std::move(state));

        Evaluations current{{std::move(state), {}}};
        for (std::size_t index = 0; index < node.children.size(); ++index) {
            Evaluations next;
            for (auto& left : current) {
                for (auto& right : evaluate(node.children[index], std::move(left.state))) {
                    if (node.kind == "binary" && index == 1 && right.state.flow == Flow::Next) {
                        if (node.text == "==" || node.text == "!=") {
                            right.value = compare(node, left.value, right.value);
                        } else if (node.text == "/" && (node.type.name == "int" || node.type.name == "uint32")) {
                            append(next, checkedDivision(node, left.value, std::move(right)));
                            continue;
                        }
                    }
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
            } else if (node.kind == "unary" && node.text == "-" && value.value.integer &&
                       *value.value.integer != std::numeric_limits<std::int64_t>::min()) {
                value.value.integer = -*value.value.integer;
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

    Evaluations checkedDivision(const Expression& node, const Value& left, Evaluation right)
    {
        const auto divisor = right.value.integer;
        const auto dividend = left.integer;
        const auto minimum = std::numeric_limits<std::int64_t>::min();
        const bool signedDivision = node.type.name == "int";
        const bool mayDivideByZero = !divisor || *divisor == 0;
        const bool mayOverflow = signedDivision && (!dividend || *dividend == minimum) &&
            (!divisor || *divisor == -1);
        const bool alwaysFails = divisor == 0 || (signedDivision && dividend == minimum && divisor == -1);

        right.value = {};
        Evaluations paths;
        if (mayDivideByZero || mayOverflow) {
            auto fault = right.state;
            fault.flow = Flow::Throw;
            fault.exit = node.offset;
            paths.push_back({std::move(fault), {}});
        }
        if (!alwaysFails)
            paths.push_back(std::move(right));
        return paths;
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
        if (left.kind == ValueKind::Outcome && left.invocation)
            result.inspectedStops.insert(*left.invocation);
        if (right.kind == ValueKind::Outcome && right.invocation)
            result.inspectedStops.insert(*right.invocation);
        return result;
    }

    Value member(const Expression& node, const Value& receiver)
    {
        if (node.text == "handle" && receiver.kind == ValueKind::Started)
            return {ValueKind::Handle, receiver.invocation, {}};
        if (node.text == "outcome") {
            if (receiver.kind == ValueKind::Started)
                return {ValueKind::Outcome, std::nullopt, "Started"};
            if (receiver.kind == ValueKind::Rejected)
                return {ValueKind::Outcome, std::nullopt, "rejected"};
            if (receiver.kind == ValueKind::StopResult)
                return {ValueKind::Outcome, receiver.invocation, receiver.text};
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
                    if (argument.state.flow != Flow::Next) {
                        result.push_back(std::move(argument));
                        continue;
                    }
                    State state = std::move(argument.state);
                    auto callerLocals = std::move(state.locals);
                    state.locals.clear();
                    state.locals.emplace(method.parameters.front().name, argument.value);
                    for (auto& resultPath : evaluate(method.body.front().expression, std::move(state))) {
                        resultPath.state.locals = callerLocals;
                        if (resultPath.state.flow != Flow::Next)
                            resultPath.state.exit = node.offset;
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
                result.push_back({next, {ValueKind::Rejected, std::nullopt, {}}});
                const Invocation launch{next.nextIdentity++, node.offset};
                next.needsStop.insert(launch);
                next.live.insert(launch);
                result.push_back({std::move(next), {ValueKind::Started, launch, {}}});
            } else if (node.resolution == "process_stop") {
                const auto launch = argument.value.kind == ValueKind::Handle ? argument.value.invocation : std::nullopt;
                const Invocation stop{next.nextIdentity++, node.offset};
                next.needsOutcome.emplace(stop, launch ? std::optional(launch->offset) : std::nullopt);
                if (launch && next.live.contains(*launch)) {
                    next.needsStop.erase(*launch);
                    result.push_back({next, {ValueKind::StopResult, stop, "Failed"}});
                    result.push_back({next, {ValueKind::StopResult, stop, "InvalidRequest"}});
                    next.live.erase(*launch);
                    result.push_back({next, {ValueKind::StopResult, stop, "Stopped"}});
                    result.push_back({std::move(next), {ValueKind::StopResult, stop, "ReapDeferred"}});
                } else if (launch) {
                    result.push_back({std::move(next), {ValueKind::StopResult, stop, "InvalidRequest"}});
                } else {
                    result.push_back({std::move(next), {ValueKind::StopResult, stop, {}}});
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
