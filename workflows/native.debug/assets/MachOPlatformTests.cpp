// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Target.hpp"

#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

using namespace pipelang::models::native_ir;

std::string readObject(const char* path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot read object: " + std::string(path));
    return std::string(std::istreambuf_iterator<char>(input), {});
}

void expectMatch(const Target& target, std::string_view object, bool expected, std::string_view label)
{
    if (matchesObjectTarget(object, target) != expected)
        throw std::runtime_error("unexpected object admission: " + std::string(label));
}

void appendWord(std::string& object, std::uint32_t word)
{
    for (unsigned shift = 0; shift < 32; shift += 8)
        object.push_back(static_cast<char>((word >> shift) & 0xff));
}

// Keep the real ARM64 CPU and file type. Isolate the command table so the
// expected result does not depend on which segments this LLVM version emits.
std::string withCommands(std::string_view original, std::uint32_t count,
                         std::initializer_list<std::uint32_t> words)
{
    std::string object(original.substr(0, 16));
    appendWord(object, count);
    appendWord(object, static_cast<std::uint32_t>(words.size() * 4));
    object.append(original.substr(24, 8));
    for (const auto word : words)
        appendWord(object, word);
    return object;
}

void checkDeployment(std::string_view original)
{
    auto target = findTarget("macos-arm64");
    constexpr std::uint32_t macOS12_1_2 = 0x000c0102;
    constexpr std::uint32_t sdkVersion = 0x001a0000;
    const auto modern = withCommands(original, 1, {0x32, 24, 1, macOS12_1_2, sdkVersion, 0});
    const auto legacy = withCommands(original, 1, {0x24, 16, macOS12_1_2, sdkVersion});
    expectMatch(target, modern, true, "object without final deployment selection");
    for (const auto version : {"11", "12.1", "12.1.1"}) {
        target.selectMacDeployment(version);
        expectMatch(target, modern, false, "newer object");
        expectMatch(target, legacy, false, "newer legacy object");
    }
    for (const auto version : {"12.1.2", "12.10", "13", "65535.255.255"}) {
        target.selectMacDeployment(version);
        expectMatch(target, modern, true, "compatible object with newer SDK");
        expectMatch(target, legacy, true, "compatible legacy object with newer SDK");
    }
    for (const auto version : {"", "0", ".12", "12.", "12..1", "12.1.2.3", "12.1x", "-1",
                               "65536", "12.256", "12.0.256", "4294967296"}) {
        try {
            target.selectMacDeployment(version);
        } catch (const std::invalid_argument&) {
            continue;
        }
        throw std::runtime_error("accepted invalid macOS version: " + std::string(version));
    }
}

void checkCommands(std::string_view original)
{
    const auto& target = findTarget("macos-arm64");
    constexpr std::uint32_t buildVersion = 0x32;
    constexpr std::uint32_t minimumMacOS = 0x24;
    constexpr std::uint32_t minimumIOS = 0x25;
    constexpr std::uint32_t macOS = 1;
    constexpr std::uint32_t macOS11 = 0x000b0000;

    const auto withTool = withCommands(original, 1, {buildVersion, 32, macOS, macOS11, 0, 1, 1, 0});
    expectMatch(target, withTool, true, "macOS with tool metadata");
    for (std::size_t size = 0; size < withTool.size(); ++size)
        expectMatch(target, std::string_view(withTool).substr(0, size), false, "truncated command table");

    expectMatch(target, withCommands(original, 0, {}), false, "missing platform");
    expectMatch(target, withCommands(original, 1, {buildVersion, 24, macOS, 0, 0, 0}),
                false, "missing minimum version");
    expectMatch(target, withCommands(original, 1, {buildVersion, 24, 0, macOS11, 0, 0}),
                false, "unspecified platform");
    expectMatch(target, withCommands(original, 1, {buildVersion, 24, macOS, macOS11, 0, 1}),
                false, "missing tool record");
    expectMatch(target, withCommands(original, 1, {buildVersion, 24, macOS, macOS11, 0, 0, 1, 0}),
                false, "unaccounted command bytes");
    expectMatch(target, withCommands(original, 2, {buildVersion, 24, macOS, macOS11, 0, 0}),
                false, "missing command");
    expectMatch(target, withCommands(original, 2, {minimumMacOS, 16, macOS11, 0, minimumIOS, 16, 0, 0}),
                false, "conflicting platform");
    expectMatch(target, withCommands(original, 2, {minimumMacOS, 16, macOS11, 0,
                                                   buildVersion, 24, macOS, macOS11, 0, 0}),
                false, "duplicate platform");
    expectMatch(target, withCommands(original, 2, {minimumMacOS, 16, macOS11, 0, 2, 0}),
                false, "zero length after platform");
}

}

int main(int argc, char** argv)
{
    if (argc != 5)
        return 2;

    try {
        const auto& arm = findTarget("macos-arm64");
        const auto& intel = findTarget("macos-x64");
        const auto desktop = readObject(argv[1]);
        const auto legacy = readObject(argv[2]);
        const auto device = readObject(argv[3]);
        const auto simulator = readObject(argv[4]);
        expectMatch(arm, desktop, true, "macOS ARM64");
        expectMatch(intel, legacy, true, "legacy macOS Intel");
        expectMatch(intel, desktop, false, "ARM64 object on Intel");
        expectMatch(arm, legacy, false, "Intel object on ARM64");
        // The negative fixtures must pass the original CPU and object-type tests.
        for (const auto* mobile : {&device, &simulator}) {
            if (mobile->size() < 32 || mobile->compare(0, 8, desktop, 0, 8) != 0 ||
                mobile->compare(12, 4, desktop, 12, 4) != 0)
                throw std::runtime_error("expected a matching ARM64 Mach-O object header");
        }
        expectMatch(arm, device, false, "iOS device");
        expectMatch(arm, simulator, false, "iOS simulator");
        checkCommands(desktop);
        checkDeployment(desktop);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
