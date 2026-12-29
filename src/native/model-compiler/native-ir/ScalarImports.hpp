// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "Target.hpp"
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace pipelang::models::native_ir {

// A scalar package with no native operations must be self-contained.
// Target compatibility alone permits unresolved references on hosted platforms.
class ScalarImports {
public:
    static void validate(std::string_view object, const Target& target)
    {
        const ScalarImports reader(object);
        switch (target.format) {
        case ObjectFormat::Elf:
            reader.elf(target.pointerBits() == 64);
            break;
        case ObjectFormat::Coff:
            reader.coff();
            break;
        case ObjectFormat::MachO:
            reader.mach();
            break;
        case ObjectFormat::Wasm:
            // matchesWasmScalarObject already checks the import section.
            break;
        }
    }

private:
    explicit ScalarImports(std::string_view bytes) : bytes_(bytes) {}

    static void require(bool valid)
    {
        if (!valid)
            throw std::runtime_error("checked scalar package: invalid object symbol table");
    }

    [[noreturn]] static void reject()
    {
        throw std::runtime_error("checked scalar package: undeclared external symbol");
    }

    static std::uint64_t number(std::string_view data, std::size_t offset, unsigned width)
    {
        require(offset <= data.size() && width <= data.size() - offset);
        std::uint64_t value = 0;
        for (unsigned index = 0; index < width; ++index) {
            const auto byte = static_cast<unsigned char>(data[offset + index]);
            value |= std::uint64_t{byte} << (index * 8);
        }
        return value;
    }

    std::string_view table(std::uint64_t offset, std::uint64_t count, unsigned stride) const
    {
        require(offset <= bytes_.size() && count <= (bytes_.size() - offset) / stride);
        return bytes_.substr(offset, count * stride);
    }

    void elf(bool wide) const
    {
        const unsigned word = wide ? 8 : 4;
        const unsigned sectionSize = wide ? 64 : 40;
        const unsigned symbolSize = wide ? 24 : 16;
        require(number(bytes_, wide ? 58 : 46, 2) == sectionSize);
        const auto sections = table(number(bytes_, wide ? 40 : 32, word),
                                    number(bytes_, wide ? 60 : 48, 2), sectionSize);
        bool found = false;
        for (std::size_t offset = 0; offset < sections.size(); offset += sectionSize) {
            const auto section = sections.substr(offset, sectionSize);
            const auto type = number(section, 4, 4);
            require(type != 11); // SHT_DYNSYM is outside the scalar object contract.
            if (type != 2)
                continue;
            require(!found && number(section, wide ? 56 : 36, word) == symbolSize);
            found = true;
            const auto size = number(section, wide ? 32 : 20, word);
            require(size > symbolSize && size % symbolSize == 0);
            const auto symbols = table(number(section, wide ? 24 : 16, word), size, 1);
            require(symbols.substr(0, symbolSize).find_first_not_of('\0') == std::string_view::npos);
            for (std::size_t index = symbolSize; index < symbols.size(); index += symbolSize) {
                const auto sectionIndex = number(symbols, index + (wide ? 6 : 14), 2);
                if (sectionIndex == 0 || sectionIndex == 0xfff2)
                    reject();
            }
        }
        require(found);
    }

    void coff() const
    {
        constexpr unsigned stride = 18;
        const auto offset = number(bytes_, 8, 4);
        const auto count = number(bytes_, 12, 4);
        require(offset >= 20 + 40 * number(bytes_, 2, 2) && count != 0);
        const auto symbols = table(offset, count, stride);
        for (std::size_t index = 0; index < count;) {
            const auto symbol = symbols.substr(index * stride, stride);
            if (number(symbol, 12, 2) == 0)
                reject();
            const auto auxiliary = number(symbol, 17, 1);
            require(auxiliary < count - index);
            index += 1 + auxiliary;
        }
    }

    void mach() const
    {
        auto commands = table(32, number(bytes_, 20, 4), 1);
        const auto count = number(bytes_, 16, 4);
        bool found = false;
        for (std::uint64_t index = 0; index < count; ++index) {
            const auto type = number(commands, 0, 4);
            const auto size = number(commands, 4, 4);
            require(size >= 8 && size <= commands.size());
            if (type == 2) { // LC_SYMTAB
                require(!found && size == 24);
                found = true;
                const auto symbols = table(number(commands, 8, 4), number(commands, 12, 4), 16);
                require(!symbols.empty());
                for (std::size_t offset = 0; offset < symbols.size(); offset += 16) {
                    const auto kind = number(symbols, offset + 4, 1) & 0x0e;
                    if (kind == 0 || kind == 0x0c || kind == 0x0a)
                        reject();
                }
            }
            commands.remove_prefix(size);
        }
        require(found && commands.empty());
    }

    std::string_view bytes_;
};

}
