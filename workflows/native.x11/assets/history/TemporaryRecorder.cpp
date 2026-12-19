// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pipelang/model/hosted_session.hpp>

#include <cassert>
#include <iostream>

namespace native = pipelang::native_app_v19;
extern "C" const native::HostedModel recorder;

int main()
{
    try {
        native::HostedSession session(recorder, {});
        const auto first = session.call("", {});
        const auto prefix = session.call("Extend", {});
        const auto extended = session.call("Read", {});
        assert(first.size() == 1024 && prefix.size() == first.size());
        assert(prefix.at(1023).field("index").integer() == 1023);
        assert(extended.size() == 1025 && extended.at(1024).field("label").text() == "extra");
        assert(session.call("", {}).size() == 1024);
        assert(first.at(0).field("label").text() == "sample");
        assert(extended.at(1024).field("index").integer() == 1024);
        std::cout << "Receiver list append and retained prefixes passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
