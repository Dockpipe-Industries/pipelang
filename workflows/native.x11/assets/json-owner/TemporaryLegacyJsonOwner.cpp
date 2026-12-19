// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <cassert>
#include <iostream>
#include <string>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel proof_legacy_json_owner;

int main()
{
    native::HostedSession owner(proof_legacy_json_owner, {});
    assert(owner.call("", {}).integer() > 0);
    try {
        owner.call("Finish", {pipelang::model::CancellationToken{}});
        assert(false);
    } catch (const pipelang::model::ExecutionFailure& failure) {
        assert(std::string(failure.what()).find("closed") != std::string::npos);
    }
    std::cout << "Legacy object retained invocation-owned JSON semantics\n";
}
