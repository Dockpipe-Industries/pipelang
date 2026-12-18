// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../src/native/model-compiler/compiler.hpp"
#include "../../src/native/model-compiler/ScopedResourceBudget.hpp"
#include "../../src/native/model-compiler/CompiledImplementationUnits.hpp"
#include "../../src/native/lexer/lexer.hpp"
#include "../../src/native/sdk-tools/SourceProject.hpp"
#include "../../src/native/sdk-tools/source_set.hpp"
#include "../../src/native/sdk-tools/ResourceBudgetReceipt.hpp"
#include <atomic>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>
#include <vector>

namespace {
using namespace pipelang::models;
using namespace pipelang::tools;
std::size_t checks = 0;
void check(bool condition, const std::string& message) {
    require(condition, message);
    ++checks;
}
template<class Operation>
void rejects(Operation operation, const std::string& message) {
    try {
        operation();
    } catch (const std::exception& error) {
        check(std::string(error.what()).find(message) != std::string::npos,
              "refusal omitted resource/correctness cause: " + std::string(error.what()));
        return;
    }
    throw std::runtime_error("expected refusal: " + message);
}
void budgetValuesAndScopes() {
    for (const auto& text : {"[]", "{\"tokens\":0}", "{\"tokens\":-1}", "{\"tokens\":1.5}",
                            "{\"tokens\":true}", "{\"tokens\":18446744073709551616}",
                            "{\"unknown\":1}", "{\"tokens\":1,\"tokens\":2}"})
        rejects([&] { (void)ResourceBudget::fromText(text); }, "");
    const auto defaults = resourceBudget();
    check(!budgetExceeded(9, 1, 10) && budgetExceeded(10, 1, 10) &&
          budgetExceeded(std::numeric_limits<std::size_t>::max(), 1, std::numeric_limits<std::size_t>::max()),
          "checked size_t budget accounting");
    {
        auto outer = defaults;
        outer.declarations = 512;
        ScopedResourceBudget scope(outer);
        try {
            auto inner = outer;
            inner.tokens = 4;
            ScopedResourceBudget nested(inner);
            throw std::runtime_error("fixture unwind");
        } catch (const std::runtime_error&) {}
        check(resourceBudget() == outer, "nested budget did not restore on failure");
        auto invalid = outer;
        invalid.tokens = 0;
        rejects([&] { ScopedResourceBudget failed(invalid); }, "positive");
        check(resourceBudget() == outer, "failed budget constructor changed the active profile");
        std::atomic<bool> independent{false};
        std::thread worker([&] { independent = resourceBudget() == defaults; });
        worker.join();
        check(independent, "budget profile leaked across threads");
    }
    check(resourceBudget() == defaults, "outer budget did not restore");
}
void compilerAdmissionAndCorrectness() {
    const std::string record = "public Record Value { public int number = 1; }";
    for (std::size_t bytes : {65535U, 65537U, 131072U}) {
        auto source = std::string(bytes - record.size(), ' ') + record;
        check(compile(source, "budget_single").at("ok") == true, "large individual source rejected");
    }
    auto low = resourceBudget();
    low.inputBytes = 16;
    {
        ScopedResourceBudget scope(low);
        rejects([&] { (void)compile(record, "input_budget"); }, "input_bytes");
    }
    low = resourceBudget();
    low.outputBytes = 16;
    {
        ScopedResourceBudget scope(low);
        rejects([&] { (void)compile(record, "output_budget"); }, "output_bytes");
    }
    std::vector<ModuleSource> parts;
    for (int index = 0; index < 200; ++index) {
        parts.push_back({"Many", "module Many; public Record R" + std::to_string(index) +
                         " { public int value = " + std::to_string(index) + "; }", "R" + std::to_string(index) + ".pipe"});
    }
    rejects([&] { (void)compileProjectModules(parts, "Many", "many"); }, "declaration");
    auto raised = resourceBudget();
    raised.declarations = 512;
    {
        ScopedResourceBudget scope(raised);
        check(compileProjectModules(parts, "Many", "many").at("ok") == true, "configured declarations did not admit the project");
        parts.push_back({"Many", "module Many; public Record Box<T> { public T value; } public Record Use { public Box<int> box; }", "Generic.pipe"});
        check(compileProjectModules(parts, "Many", "many").at("ok") == true, "generic expansion retained a hidden declaration ceiling");
        parts.push_back(parts.front());
        parts.back().path = "Duplicate.pipe";
        rejects([&] { (void)compileProjectModules(parts, "Many", "many"); }, "duplicate");
    }
    std::string late = "module Late;\n" + std::string(80000, ' ') + "public Record Bad { public Unknown value; }";
    try {
        (void)compileProjectModules({{"Late", late, "late/Late.pipe"}}, "Late", "late");
        throw std::runtime_error("late type error accepted");
    } catch (const Diagnostic& error) {
        check(error.path == "late/Late.pipe" && error.offset >= 80000, "late type diagnostic lost its source identity/offset");
    }
    late = "module Late;\n" + std::string(80000, ' ') + "@";
    try {
        (void)compileProjectModules({{"Late", late, "late/Late.pipe"}}, "Late", "late");
        throw std::runtime_error("late lexical error accepted");
    } catch (const Diagnostic& error) {
        check(error.path == "late/Late.pipe" && error.offset == late.size() - 1, "late lexer diagnostic offset truncated");
    }
    const auto flooded = pipelang::native::lex(std::string(1024 * 1024, ';'), pipelang::native::NumericSyntax::Binary64, 8);
    check(flooded.failure && flooded.failure->start == 7, "lexer did not enforce token allocation budget early");
    const auto repeated = std::string(128 * 1024, ' ') + record;
    for (int index = 0; index < 20; ++index)
        check(compile(repeated, "repeated").at("ok") == true, "repeated large source compilation changed behavior");
    auto unitsBudget = resourceBudget();
    unitsBudget.implementationUnits = 300;
    {
        ScopedResourceBudget scope(unitsBudget);
        CompiledImplementationUnits units("unit_budget");
        for (int index = 0; index < 300; ++index)
            units.addOwner("Owner" + std::to_string(index));
        check(units.files().size() == 300, "compiled implementation retained its hidden 256 unit ceiling");
        rejects([&] { units.addOwner("Excess"); }, "implementation_units");
    }
}
void expandedLayoutAdmission() {
    const auto defaults = resourceBudget();
    check(defaults.expandedValueLeaves == 256, "expanded layout default changed");
    const auto compileLayout = [](std::size_t extent) {
        // One record node plus one array wrapper plus extent scalar nodes.
        const auto source = "module Layout; public Record Value { public FixedArray<int," +
            std::to_string(extent) + "> cells; }";
        return compileProjectModules({{"Layout", source, "Layout.pipe"}}, "Layout", "layout_profile");
    };
    check(compileLayout(254).at("ok") == true, "default exact 256-node layout refused");
    rejects([&] { (void)compileLayout(255); }, "expanded value layout limit exceeded");
    {
        auto profile = ResourceBudget::fromText(R"({"expanded_value_leaves":512})");
        ScopedResourceBudget scope(profile);
        check(compileLayout(510).at("ok") == true, "selected exact 512-node layout refused");
        rejects([&] { (void)compileLayout(511); }, "expanded value layout limit exceeded");
        check(resourceBudgetReceipt().at("profile").at("expanded_value_leaves") == 512,
              "expanded layout policy missing from receipt");
    }
    rejects([&] { (void)compileLayout(255); }, "expanded value layout limit exceeded");
    for (const auto& text : {R"({"expanded_value_leaves":0})", R"({"expanded_value_leaves":-1})",
                            R"({"expanded_value_leaves":1.5})", R"({"expanded_value_leaves":true})",
                            R"({"expanded_value_leaves":512,"expanded_value_leaves":512})"})
        rejects([&] { (void)ResourceBudget::fromText(text); }, "");
    rejects([] { (void)ResourceBudget::fromText(R"({"expanded_value_leaves":65537})"); },
            "65536 admission maximum");
    auto invalid = defaults;
    invalid.expandedValueLeaves = ResourceBudget::maximumExpandedValueLeaves + 1;
    rejects([&] { ScopedResourceBudget scope(invalid); }, "65536 admission maximum");
    check(resourceBudget() == defaults, "invalid layout policy changed active profile");
    {
        ScopedResourceBudget scope(ResourceBudget::fromText(R"({"expanded_value_leaves":1})"));
        check(compile("public Record Empty {}", "empty_layout").at("ok") == true,
              "minimum exact one-node layout refused");
        rejects([&] { (void)compileLayout(0); }, "expanded value layout limit exceeded");
    }
    {
        ScopedResourceBudget scope(ResourceBudget::fromText(R"({"expanded_value_leaves":65536})"));
        // Fifteen (1 + 4096)-node arrays plus a (1 + 4079)-node tail
        // and the enclosing record exactly fill the hard admission maximum.
        std::string maximum = "module Layout; public Record Value { ";
        for (int index = 0; index < 15; ++index)
            maximum += "public FixedArray<int,4096> cells" + std::to_string(index) + "; ";
        const auto maximumLayout = maximum + "public FixedArray<int,4079> tail; }";
        check(compileProjectModules({{"Layout", maximumLayout, "Layout.pipe"}}, "Layout", "layout_profile").at("ok") == true,
              "exact 65536-node admitted shape refused");
        const auto excessLayout = maximum + "public FixedArray<int,4080> tail; }";
        rejects([&] {
            (void)compileProjectModules({{"Layout", excessLayout, "Layout.pipe"}}, "Layout", "layout_profile");
        }, "expanded value layout limit exceeded");
        check(compileLayout(4096).at("ok") == true, "maximum fixed array extent was not admitted");
        rejects([&] { (void)compileLayout(4097); }, "FixedArray");
        const auto aggregate = "module Layout; public Record Value { "
            "public FixedArray<FixedArray<int,64>,64> cells; }";
        rejects([&] {
            (void)compileProjectModules({{"Layout", aggregate, "Layout.pipe"}}, "Layout", "layout_profile");
        }, "aggregate fixed value layout limit exceeded");
        const auto recursive = "module Layout; public Record Value { public Value next; }";
        rejects([&] {
            (void)compileProjectModules({{"Layout", recursive, "Layout.pipe"}}, "Layout", "layout_profile");
        }, "recursive record value graph");
        std::string deep = "public Record R0 { public int value; }\n";
        for (int index = 1; index < 31; ++index)
            deep += "public Record R" + std::to_string(index) + " { public R" +
                std::to_string(index - 1) + " value; }\n";
        check(compile(deep, "deep_layout").at("ok") == true, "exact 32-level layout depth refused");
        deep += "public Record R31 { public R30 value; }\n";
        rejects([&] { (void)compile(deep, "deep_layout"); }, "value layout depth limit exceeded");
    }
    check(resourceBudget() == defaults, "layout profile did not restore");
}
void sdkAdmission(const fs::path& root) {
    fs::create_directories(root / "src");
    atomicWrite(root / "src/Entry.pipe", "module Entry; import Data; public Record Request { public Value value; }");
    atomicWrite(root / "src/Data.pipe", "module Data;\n" + std::string(80000, ' ') + "public Record Value { public int value; }");
    const auto project = SourceProject::load(root, "src", "Entry.pipe");
    check(project.dependencies().size() == 2, "SDK rejected large individual file/closure");
    project.verifyUnchanged();
    auto low = resourceBudget();
    low.indexedBytes = 65536;
    {
        ScopedResourceBudget scope(low);
        rejects([&] { (void)SourceProject::load(root, "src", "Entry.pipe"); }, "indexed_bytes");
    }
    atomicWrite(root / "src/Unused.pipe", "module Unused; @");
    rejects([&] { (void)SourceProject::load(root, "src", "Entry.pipe"); }, "offset");
    fs::remove(root / "src/Unused.pipe");
    atomicWrite(root / "sources.json", canonical(Json{{"protocol", "pipelang.native-model-source-set.v1"}, {"entry", "Entry"},
        {"modules", Json::array({{{"name", "Entry"}, {"path", "src/Entry.pipe"}}, {{"name", "Data"}, {"path", "src/Data.pipe"}}})}}));
    check(SourceSet::load(root / "sources.json").dependencies().size() == 3, "source-set loader retained a byte ceiling");
    low = resourceBudget();
    low.outputBytes = 16;
    {
        ScopedResourceBudget scope(low);
        rejects([&] { (void)SourceSet::load(root / "sources.json").information(); }, "output_bytes");
    }
    const auto profile = root / "limits.json";
    atomicWrite(profile, "{\"declarations\":512}");
    {
        ScopedResourceBudget scope(ResourceBudget::fromText(readFile(profile, 65536)), profile.string(), fileHash(profile));
        check(resourceBudgetReceipt().at("source_sha256") == fileHash(profile), "profile source hash missing");
        atomicWrite(profile, "{\"declarations\":256}");
        rejects([&] { (void)resourceBudgetReceipt(); }, "changed during compilation");
    }
}

// CMake wraps diagnostics according to the length of the installed SDK path.
std::string diagnosticWords(const std::string& text) {
    std::istringstream input(text);
    std::string normalized;
    for (std::string word; input >> word;) {
        if (!normalized.empty())
            normalized += ' ';
        normalized += word;
    }
    return normalized;
}

void sdkCmakeProfile(const fs::path& prefix, const fs::path& root) {
    require(!fs::exists(root), "SDK profile fixture must be fresh");
    fs::create_directories(root / "src");
    std::string source = "module Profile;\n";
    for (int index = 0; index < 200; ++index)
        source += "public Record R" + std::to_string(index) + " { public int value = 1; }\n";
    atomicWrite(root / "src/Entry.pipe", source);
    const auto profile = root / "limits.json";
    atomicWrite(profile, "{\"declarations\":128}\n");
    atomicWrite(root / "CMakeLists.txt", R"cmake(cmake_minimum_required(VERSION 3.21)
project(ResourceProfileConsumer LANGUAGES CXX)
find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
pipelang_add_model(profile_model PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    SOURCE_ROOT src ENTRY Entry.pipe NAMESPACE resource_profile
    RESOURCE_BUDGET "${CMAKE_CURRENT_SOURCE_DIR}/limits.json"
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
)cmake");
    const auto cmake = nativeTool("cmake").string();
    auto configured = process({cmake, "-S", root.string(), "-B", (root / "build").string(),
                               "-DCMAKE_PREFIX_PATH=" + prefix.string()}, {}, std::chrono::seconds(60), 4U << 20);
    check(configured.exit == 0, "profile CMake configure failed: " + configured.diagnostic);
    auto build = [&] {
        return process({cmake, "--build", (root / "build").string(), "--parallel", "1", "--target", "profile_model_generate"},
                       {}, std::chrono::seconds(60), 4U << 20);
    };
    auto refused = build();
    check(refused.exit != 0 && (refused.output + refused.diagnostic).find("declaration") != std::string::npos,
          "low profile did not reject generated declarations");
    check(!fs::exists(root / "build/generated/bindings.json"), "failed profile published partial output");
    atomicWrite(profile, "{\"declarations\":512}\n");
    const auto accepted = build();
    check(accepted.exit == 0, "profile dependency did not rerun generation: " + accepted.diagnostic);
    const auto receiptPath = root / "build/generated/bindings.json";
    // Some Make implementations compare mtimes only to the second. Keep
    // real dependency tracking under test without touching generated files.
    auto waitForNextInputTimestamp = [&] {
        const auto generated = fs::last_write_time(receiptPath);
        const auto nextSecond = std::chrono::floor<std::chrono::seconds>(generated) + std::chrono::seconds(1);
        const auto remaining = nextSecond - fs::file_time_type::clock::now();
        if (remaining > std::chrono::seconds(0))
            std::this_thread::sleep_for(remaining);
    };
    const auto receiptBytes = readFile(receiptPath, 4U << 20);
    const auto receipt = parseJson(receiptBytes, 4U << 20);
    check(receipt.at("resource_budget").at("profile").at("declarations") == 512 &&
          receipt.at("resource_budget").at("source_sha256") == fileHash(profile), "profile receipt/hash mismatch");
    const auto manifest = parseJson(readFile(root / "build/generated/model.json", 4U << 20), 4U << 20);
    check(manifest.at("records").size() == 200, "configured SDK compilation truncated source declarations");
    waitForNextInputTimestamp();
    atomicWrite(profile, "{\"declarations\":512,\"tokens\":1}\n");
    refused = build();
    check(refused.exit != 0 && (refused.output + refused.diagnostic).find("tokens") != std::string::npos,
          "changed low token profile was not re-admitted");
    check(readFile(receiptPath, 4U << 20) == receiptBytes, "refused changed profile replaced prior accepted output");

    // Reuse the installed SDK/CMake route with independent layout pressure.
    // None of these sources exceed the default declaration or token budgets.
    atomicWrite(root / "src/Entry.pipe", R"pipe(module Profile;
public Record Value { public FixedArray<int,510> cells; }
)pipe");
    atomicWrite(profile, "{}\n");
    refused = build();
    check(refused.exit != 0 &&
          diagnosticWords(refused.output + "\n" + refused.diagnostic).find("expanded value layout") != std::string::npos,
          "installed SDK did not preserve default expanded layout refusal: " + refused.output + refused.diagnostic);
    check(readFile(receiptPath, 4U << 20) == receiptBytes, "default layout refusal replaced accepted output");
    atomicWrite(profile, "{\"expanded_value_leaves\":512}\n");
    const auto admittedLayout = build();
    check(admittedLayout.exit == 0, "selected layout profile did not admit exact boundary: " +
          admittedLayout.output + admittedLayout.diagnostic);
    const auto layoutReceiptBytes = readFile(receiptPath, 4U << 20);
    const auto layoutReceipt = parseJson(layoutReceiptBytes, 4U << 20);
    check(layoutReceipt.at("resource_budget").at("profile").at("expanded_value_leaves") == 512 &&
          layoutReceipt.at("resource_budget").at("source_sha256") == fileHash(profile),
          "selected layout receipt/hash mismatch");
    atomicWrite(root / "LayoutConsumer.cpp", R"cpp(#include "Types.hpp"
#include <pipelang/model/collection.hpp>
#include <string>

int main() {
    using Value = resource_profile::source::Profile::Value;
    Value value;
    value.cells.set(509, 17);
    resource_profile::validate(value);
    if (value.cells.at(509) != 17 || resource_profile::ownedElements(value) != 510)
        return 1;
    auto values = pipelang::model::List<Value>::Empty();
    for (int index = 0; index < 8; ++index)
        values.add(value);
    try {
        values.add(value);
        return 2;
    } catch (const pipelang::model::ExecutionFailure& error) {
        if (std::string(error.what()).find("aggregate element limit") == std::string::npos)
            return 3;
    }
    // Eight (1 + 510)-element ownership costs fit; the ninth must fail atomically.
    return values.count() == 8 && values.at(7).cells.at(509) == 17 ? 0 : 4;
}
)cpp");
    for (const auto& optimization : {"-O0", "-O2"}) {
        const auto executable = nativeExecutable(root / (std::string("layout-consumer") + optimization));
        std::vector<std::string> command{
            nativeTool("c++").string(), "-std=c++20", optimization, "-pthread",
            "-I" + (prefix / "include").string(), "-I" + (root / "build/generated").string(),
            (root / "LayoutConsumer.cpp").string(), "-o", executable.string()};
#ifdef _WIN32
        // Match the standalone SDK consumers without requiring compiler DLLs on PATH.
        command.push_back("-static");
#endif
        const auto compiled = process(command, {}, std::chrono::seconds(90), 4U << 20);
        check(compiled.exit == 0, "admitted installed layout consumer failed to compile: " +
              compiled.output + compiled.diagnostic);
        const auto ran = process({executable.string()}, {}, std::chrono::seconds(30), 4U << 20);
        check(ran.exit == 0, std::string("installed layout consumer ") + optimization +
              " exited with status " + std::to_string(ran.exit) + ": " + ran.output + ran.diagnostic);
    }
    waitForNextInputTimestamp();
    atomicWrite(profile, "{\"expanded_value_leaves\":511}\n");
    refused = build();
    check(refused.exit != 0 &&
          diagnosticWords(refused.output + "\n" + refused.diagnostic).find("expanded value layout") != std::string::npos,
          "lowered layout profile was not re-admitted: " + refused.output + refused.diagnostic);
    check(readFile(receiptPath, 4U << 20) == layoutReceiptBytes, "layout refusal replaced prior accepted output");
    atomicWrite(profile, "{\"expanded_value_leaves\":65537}\n");
    refused = build();
    check(refused.exit != 0 &&
          diagnosticWords(refused.output + "\n" + refused.diagnostic).find("65536 admission maximum") != std::string::npos,
          "installed SDK accepted unsafe expanded layout admission size: " + refused.output + refused.diagnostic);
    check(readFile(receiptPath, 4U << 20) == layoutReceiptBytes, "invalid layout profile replaced prior accepted output");
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string(argv[1]) == "--sdk") {
            sdkCmakeProfile(fs::absolute(argv[2]), fs::absolute(argv[3]));
            std::cout << "SDK/CMake resource profile contracts passed: " << checks << '\n';
            return 0;
        }
        require(argc == 2, "resource budget tests need an owned fixture root");
        const auto root = fs::absolute(argv[1]);
        require(!fs::exists(root), "resource budget fixture root must be fresh");
        budgetValuesAndScopes();
        compilerAdmissionAndCorrectness();
        expandedLayoutAdmission();
        sdkAdmission(root);
        std::cout << "compiler resource budget contracts passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "compiler resource budget test failure: " << error.what() << '\n';
        return 1;
    }
}
