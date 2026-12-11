// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "syntax.hpp"

namespace pipelang::models {

using JsonRecordResolver = std::function<const Declaration&(const Declaration&, const Type&, std::size_t)>;

Program expandJsonCodec(const Declaration& declaration, const JsonRecordResolver& resolveRecord,
                       std::size_t& sourceBytes, bool standalone);

}
