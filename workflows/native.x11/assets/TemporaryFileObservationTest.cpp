// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pthread.h>

extern "C" int observe_file(pthread_t owner) noexcept;

int main()
{
    return observe_file(pthread_self());
}
