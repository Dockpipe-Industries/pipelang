// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <array>
#include <unordered_map>

namespace pipelang::native {

// Direct object entries borrow this container by const pointer for one call.
// Its producer and the object compiler must use the same C++ standard library ABI.
template<class Key, class Value>
using NativeDictionary = std::unordered_map<Key, Value>;

}
