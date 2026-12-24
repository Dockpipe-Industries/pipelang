// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "Interpolation.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <string>

int main() {
    interpolation::App model;
    assert(model.Ordered().value() == "1-2-2");
    assert(model.Describe("", -8, 4294967295u, false) == "λ : -7/4294967295 (false) ${literal}");

    std::string payload(pipelang::model::maximumStringBytes - 1, 'x');
    assert(model.Suffix(payload) == payload + "!");
    payload += 'x';
    try {
        model.Suffix(payload);
        assert(false);
    } catch (const pipelang::model::ExecutionFailure& failure) {
        assert(std::string(failure.what()) == "string byte limit exceeded");
    }
}
