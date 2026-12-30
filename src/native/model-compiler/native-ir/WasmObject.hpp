// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace pipelang::models::native_ir {

// LLVM pads section sizes to five bytes for relocation. Accept that
// encoding but never consume a sixth byte or truncate a 33-bit size.
class WasmObjectReader {
public:
    explicit WasmObjectReader(std::string_view bytes) : bytes_(bytes) {}

    bool empty() const { return bytes_.empty(); }

    std::uint8_t byte()
    {
        require(!empty());
        const auto value = static_cast<std::uint8_t>(bytes_.front());
        bytes_.remove_prefix(1);
        return value;
    }

    std::uint32_t number()
    {
        std::uint32_t value = 0;
        for (unsigned shift = 0; shift <= 28; shift += 7) {
            const auto part = byte();
            if (shift == 28)
                require(part <= 15);
            value |= static_cast<std::uint32_t>(part & 127) << shift;
            if (part < 128)
                return value;
        }
        throw std::invalid_argument("invalid wasm32 integer");
    }

    std::string_view field()
    {
        const auto length = number();
        require(length <= bytes_.size());
        const auto result = bytes_.substr(0, length);
        bytes_.remove_prefix(length);
        return result;
    }

    void checkImports()
    {
        // These two linker inputs become module-local storage. All host
        // functions and external tables are outside the scalar profile.
        const auto count = number();
        require(count == 1 || count == 2);
        require(field() == "env" && field() == "__linear_memory" && byte() == 2);
        require(number() == 0 && number() == 0);
        if (count == 2) {
            require(field() == "env" && field() == "__stack_pointer" && byte() == 3);
            require(byte() == 0x7f && byte() == 1);
        }
        require(empty());
    }

    void checkLinking()
    {
        // Version 2, symbol table only. No init functions or data segments.
        require(number() == 2 && byte() == 8);
        WasmObjectReader symbols(field());
        require(empty() && symbols.number() > 0 && !symbols.empty());
    }

    void checkTarget(std::string_view target)
    {
        bool tagged = false;
        bool linking = false;
        unsigned previous = 0;
        std::uint32_t functions = 0;
        while (!empty()) {
            const auto kind = byte();
            WasmObjectReader section(field());
            if (kind == 0) {
                const auto name = section.field();
                if (name == "pipelang.target") {
                    require(!tagged && section.bytes_ == target);
                    tagged = true;
                } else if (name == "linking") {
                    require(!linking);
                    section.checkLinking();
                    linking = true;
                } else {
                    require(name.starts_with(".debug_") || name.starts_with("reloc..debug_") ||
                            name == "reloc.CODE" || name == "producers" || name == "target_features");
                }
                continue;
            }
            if (kind == 1) {
                require(previous == 0 && section.number() > 0);
            } else if (kind == 2) {
                require(previous == 1);
                section.checkImports();
            } else if (kind == 3) {
                require(previous == 2);
                functions = section.number();
                require(functions > 0 && functions <= section.bytes_.size());
                for (std::uint32_t index = 0; index < functions; ++index)
                    section.number();
                require(section.empty());
            } else if (kind == 10) {
                require(previous == 3 && section.number() == functions);
                for (std::uint32_t index = 0; index < functions; ++index) {
                    const auto body = section.field();
                    require(!body.empty() && body.back() == 0x0b);
                }
                require(section.empty());
            } else {
                throw std::invalid_argument("unexpected wasm32 section");
            }
            previous = kind;
        }
        require(previous == 10 && tagged && linking);
    }

private:
    static void require(bool valid)
    {
        if (!valid)
            throw std::invalid_argument("invalid scalar wasm32 object");
    }

    std::string_view bytes_;
};

// Check target identity and the scalar section boundary. LLD and the
// engine independently validate relocation records and executable code.
inline bool matchesWasmScalarObject(std::string_view object, std::string_view target)
{
    constexpr std::string_view header("\0asm\1\0\0\0", 8);
    if (!object.starts_with(header))
        return false;
    try {
        WasmObjectReader(object.substr(header.size())).checkTarget(target);
        return true;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

}
