// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

namespace pipelang::models {

struct CInteropField {
    Field declaration;
    std::size_t byteOffset;
};

struct CInteropLayout {
    std::string name;
    std::size_t size;
    std::size_t alignment;
    std::size_t offset;
    std::vector<CInteropField> fields;
};

struct CInteropImport {
    Method declaration;
    std::string release;
    std::string successOperator;
    Expr successValue;
    std::string resourceKey;
    bool releases = false;
};

struct CInteropSource {
    Program program;
    std::vector<std::string> headers;
    std::vector<std::string> opaqueTypes;
    std::vector<CInteropLayout> layouts;
    std::vector<Field> constants;
    std::vector<CInteropImport> imports;
};

CInteropSource parseCInterop(const std::string& source);

}
