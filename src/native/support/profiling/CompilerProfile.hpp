// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <chrono>
#include <cstddef>

namespace pipelang::profiling {

enum class Phase {
    Startup, InputVerification, SdkVerification, ProjectDiscovery, Parsing,
    Binding, TypeChecking, Lowering, IrEmission, GeneratedSourceEmission,
    CompilerSubprocess, ObjectEmission, Linking, DebugSymbols, Count
};

// Only instrumented CLI entry points enable spans. Library calls and the
// default CLI path read no clocks and allocate no trace storage per span.
class Span {
public:
    explicit Span(Phase phase);
    ~Span() { finish(); }
    Span(const Span&) = delete;
    Span& operator=(const Span&) = delete;
    void finish();

private:
    Phase phase_;
    bool active_;
    Span* parent_ = nullptr;
    std::chrono::steady_clock::time_point started_;
    std::chrono::nanoseconds nested_{};
};

template<typename Function>
decltype(auto) measure(Phase phase, Function&& function)
{
    const Span span(phase);
    return function();
}

using Command = int (*)(int, char**);
int run(const char* tool, Command command, int argc, char** argv);
bool enabled();
void recordDiagnostic();

}
