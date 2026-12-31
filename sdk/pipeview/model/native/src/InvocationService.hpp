// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <mutex>

namespace pipelang::native_app_v19 {

// Keep the deleter with the first use. Destroying an empty invocation must
// not link a service's cleanup implementation into every hosted executable.
template<class Service>
class InvocationService {
public:
    Service& get()
    {
        std::call_once(initialized_, [this] {
            instance_ = std::make_shared<Service>();
        });
        return *instance_;
    }

private:
    std::once_flag initialized_;
    std::shared_ptr<Service> instance_;
};

}
