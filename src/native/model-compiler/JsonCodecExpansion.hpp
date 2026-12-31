// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

#include <map>

namespace pipelang::models {

using JsonRecordResolver = std::function<const Declaration&(const Declaration&, const Type&, std::size_t)>;

// Scalar and collection operations do not depend on the record's wire naming.
struct JsonCodecSupport {
    std::string name;
    std::map<std::string, std::size_t> indices;
    std::string methods;
};

Program expandJsonSupport(const JsonCodecSupport& support, const Declaration& owner,
                          std::size_t& sourceBytes);

Program expandJsonCodec(const Declaration& declaration, const JsonRecordResolver& resolveRecord,
                       std::size_t& sourceBytes, bool standalone, JsonCodecSupport* support);

}
