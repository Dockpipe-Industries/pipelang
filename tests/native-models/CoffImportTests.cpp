// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "../../src/native/model-compiler/native-ir/CoffImport.hpp"

namespace {
using namespace pipelang::models::native_ir;
using namespace std::string_view_literals;

constexpr Target windowsArm{
    "windows-arm64", "aarch64-pc-windows-msvc", ObjectFormat::Coff, Architecture::Arm64,
    TargetEnvironment::Windows, ".obj", {"aarch64", "winarm64-llp64", "hard", 64},
    "aarch64-w64-windows-gnu"};
constexpr Target windowsX64{
    "windows-x64", "x86_64-pc-windows-msvc", ObjectFormat::Coff, Architecture::X64,
    TargetEnvironment::Windows, ".obj", {"x86-64", "win64-llp64", "sse2", 64},
    "x86_64-w64-windows-gnu"};
constexpr Target linuxX64{
    "linux-x64", "x86_64-unknown-linux-gnu", ObjectFormat::Elf, Architecture::X64,
    TargetEnvironment::Linux, ".o", {"x86-64", "sysv-lp64", "sse2", 64},
    "x86_64-unknown-linux-gnu"};

// A version-zero header is followed by the symbol and module names.
// "Sleep" and "kernel32.dll" occupy 19 bytes including terminators.
constexpr auto armImport =
    "\0\0\xff\xff\0\0\x64\xaa"  // signature, version, machine
    "\0\0\0\0\x13\0\0\0"        // timestamp, payload size
    "\0\0\4\0"                  // hint, named code import
    "Sleep\0kernel32.dll\0"sv;
constexpr auto x64Import =
    "\0\0\xff\xff\0\0\x64\x86"
    "\0\0\0\0\x13\0\0\0"
    "\0\0\4\0"
    "Sleep\0kernel32.dll\0"sv;

static_assert(matchesNamedCoffImport(armImport, windowsArm));
static_assert(matchesNamedCoffImport(x64Import, windowsX64));
static_assert(!matchesNamedCoffImport(x64Import, windowsArm));
static_assert(!matchesNamedCoffImport(armImport, windowsX64));
static_assert(!matchesNamedCoffImport(x64Import, linuxX64));
static_assert(!matchesNamedCoffImport(armImport.substr(0, 19), windowsArm));
static_assert(!matchesNamedCoffImport(armImport.substr(0, armImport.size() - 1), windowsArm));

constexpr auto ordinal =
    "\0\0\xff\xff\0\0\x64\x86\0\0\0\0\x13\0\0\0\0\0\0\0"
    "Sleep\0kernel32.dll\0"sv;
constexpr auto missingTerminator =
    "\0\0\xff\xff\0\0\x64\x86\0\0\0\0\x13\0\0\0\0\0\4\0"
    "Sleep\0kernel32.dll!"sv;
constexpr auto path =
    "\0\0\xff\xff\0\0\x64\x86\0\0\0\0\x13\0\0\0\0\0\4\0"
    "Sleep\0../ernel.dll\0"sv;
constexpr auto importedOperation =
    "\0\0\xff\xff\0\0\x64\x86\0\0\0\0\x2d\0\0\0\0\0\4\0"
    "pipelang_dependency_v1_tls_read\0kernel32.dll\0"sv;

static_assert(!matchesNamedCoffImport(ordinal, windowsX64));
static_assert(!matchesNamedCoffImport(missingTerminator, windowsX64));
static_assert(!matchesNamedCoffImport(path, windowsX64));
static_assert(importedOperation.size() == 20 + 45);
static_assert(!matchesNamedCoffImport(importedOperation, windowsX64));

constexpr auto emptyDebug =
    "\x64\xaa\0\0\0\0\0\0"
    "\x14\0\0\0\0\0\0\0"
    "\0\0\0\0\4\0\0\0"sv;
static_assert(matchesEmptyCoffDebugMember("crate.rcgu.dwo", emptyDebug, windowsArm));
static_assert(!matchesEmptyCoffDebugMember("crate.rcgu.dwo", emptyDebug, windowsX64));
static_assert(!matchesEmptyCoffDebugMember("crate.rcgu.o", emptyDebug, windowsArm));
static_assert(!matchesEmptyCoffDebugMember("crate.rcgu.dwo", emptyDebug.substr(0, 20), windowsArm));
}
