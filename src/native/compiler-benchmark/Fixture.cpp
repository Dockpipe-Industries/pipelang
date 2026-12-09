// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Fixture.hpp"

namespace pipelang::benchmark {
namespace {
void writeChanged(const fs::path& path, const std::string& contents) {
    if (!fs::exists(path) || tools::readFile(path, 1U << 20) != contents)
        tools::atomicWrite(path, contents);
}

std::string writeChain(int locals, std::string previous, std::string_view declaration,
                       std::string_view indent, std::string_view semicolon,
                       std::string_view returnKeyword) {
    std::string code;
    for (int index = 1; index <= locals; ++index) {
        const std::string next = "value" + std::to_string(index);
        code += std::string(indent) + std::string(declaration);
        code += next + (declaration.empty() ? " := " : " = ");
        code += previous + " + " + std::to_string(index);
        code += std::string(semicolon) + "\n";
        previous = next;
    }
    return code + std::string(indent) + std::string(returnKeyword) + previous +
        std::string(semicolon) + "\n";
}

void writePipe(const Fixture& fixture, const fs::path& source, int multiplier) {
    std::string main = "module Probe;\n";
    if (fixture.multipleFiles) {
        main += "import Probe.Helpers;\n";
        writeChanged(source / "Helper.pipe",
            "module Probe.Helpers;\n"
            "public Class Helper {\n"
            "    public static pure int Adjust(int input) => input * " +
            std::to_string(multiplier) + " + 7;\n}\n");
    }
    main += "public Class App {\n    public static pure int Run(int input) {\n";
    main += writeChain(fixture.locals, fixture.multipleFiles ? "Helper.Adjust(input)" : "input",
                       "int ", "        ", ";", "return ");
    main += "    }\n}\n";
    writeChanged(source / "Entry.pipe", main);

    Json modules = Json::array({{{"name", "Probe"}, {"path", "Entry.pipe"}, {"source", main}}});
    if (fixture.multipleFiles) {
        modules.push_back({{"name", "Probe.Helpers"}, {"path", "Helper.pipe"},
            {"source", tools::readFile(source / "Helper.pipe", 1U << 16)}});
    }
    writeChanged(source.parent_path() / "analysis.json", tools::canonical({
        {"protocol", "pipelang.native-model-analysis.v1"}, {"modules", modules}, {"entry", "Probe"}}));
}

void writeGo(const Fixture& fixture, const fs::path& source, int multiplier) {
    if (fixture.multipleFiles) {
        writeChanged(source / "helper.go", "package main\n\n"
            "func adjust(input int64) int64 {\n    return input * " +
            std::to_string(multiplier) + " + 7\n}\n");
    }
    std::string main = "package main\n\nimport (\"fmt\"; \"os\"; \"strconv\")\n\n"
        "func run(input int64) int64 {\n";
    main += writeChain(fixture.locals, fixture.multipleFiles ? "adjust(input)" : "input",
                       "", "    ", "", "return ");
    main += "}\n\nfunc main() {\n    input, err := strconv.ParseInt(os.Args[1], 10, 64)\n"
            "    if err != nil { panic(err) }\n    fmt.Println(run(input))\n}\n";
    writeChanged(source / "main.go", main);
}

void writeRust(const Fixture& fixture, const fs::path& source, int multiplier) {
    std::string main;
    if (fixture.multipleFiles) {
        main += "mod helper;\n\n";
        writeChanged(source / "helper.rs", "pub fn adjust(input: i64) -> i64 {\n"
            "    input * " + std::to_string(multiplier) + " + 7\n}\n");
    }
    main += "fn run(input: i64) -> i64 {\n";
    main += writeChain(fixture.locals, fixture.multipleFiles ? "helper::adjust(input)" : "input",
                       "let ", "    ", ";", "return ");
    main += "}\n\nfn main() {\n"
            "    let input: i64 = std::env::args().nth(1).unwrap().parse().unwrap();\n"
            "    println!(\"{}\", run(input));\n}\n";
    writeChanged(source / "main.rs", main);
}

void writeCxx(const Fixture& fixture, const fs::path& source, int multiplier) {
    std::string main = "#include <cstdio>\n#include <cstdlib>\n\n";
    if (fixture.multipleFiles) {
        main += "long long adjust(long long input);\n\n";
        writeChanged(source / "helper.cpp", "long long adjust(long long input) {\n"
            "    return input * " + std::to_string(multiplier) + " + 7;\n}\n");
    }
    main += "long long run(long long input) {\n";
    main += writeChain(fixture.locals, fixture.multipleFiles ? "adjust(input)" : "input",
                       "long long ", "    ", ";", "return ");
    main += "}\n\nint main(int argc, char** argv) {\n"
            "    if (argc != 2)\n        return 2;\n"
            "    const long long input = std::strtoll(argv[1], nullptr, 10);\n"
            "    std::printf(\"%lld\\n\", run(input));\n}\n";
    writeChanged(source / "main.cpp", main);
}
}

std::string languageName(Language language) {
    switch (language) {
    case Language::pipe: return "pipelang";
    case Language::go: return "go";
    case Language::rust: return "rust";
    case Language::cxx: return "cpp";
    }
    throw std::logic_error("unknown benchmark language");
}

void writeFixture(const Fixture& fixture, Language language, const fs::path& source, bool edited) {
    const int multiplier = edited ? 5 : 3;
    switch (language) {
    case Language::pipe: return writePipe(fixture, source, multiplier);
    case Language::go: return writeGo(fixture, source, multiplier);
    case Language::rust: return writeRust(fixture, source, multiplier);
    case Language::cxx: return writeCxx(fixture, source, multiplier);
    }
}

std::int64_t expectedValue(const Fixture& fixture, int input, bool edited) {
    const auto adjusted = fixture.multipleFiles ? input * (edited ? 5 : 3) + 7 : input;
    const auto count = static_cast<std::int64_t>(fixture.locals);
    return adjusted + count * (count + 1) / 2;
}
}
