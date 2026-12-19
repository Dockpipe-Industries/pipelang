// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include <pthread.h>
#include <cassert>
#include <cerrno>
#include <thread>

extern "C" int observe_error(pthread_t) noexcept;

int main()
{
    std::thread worker([] {
        errno = 0;
        assert(observe_error(pthread_self()) == EBADF);
        assert(errno == EBADF);
    });
    errno = EINTR;
    worker.join();
    assert(errno == EINTR);
    assert(observe_error(pthread_self()) == EBADF);
}
