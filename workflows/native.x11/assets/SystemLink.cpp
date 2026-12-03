// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "PointerSampleFixture.h"

extern "C" int ProofIsCancelled(Display*)
{
    return 0;
}

int main()
{
    const auto owner = pthread_self();
    XEvent event{};
    ProofMotion motion{};
    const int invalidDisplay = x11_pointer_sample(owner, nullptr, 0, 0, &event, &motion);
    return invalidDisplay == -2 ? 0 : 1;
}
