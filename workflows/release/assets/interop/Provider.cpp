// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#ifdef _WIN32
#define PROVIDER_EXPORT __declspec(dllexport)
#else
#define PROVIDER_EXPORT
#endif

#ifdef INCOMPLETE_PROVIDER
extern "C" PROVIDER_EXPORT int OtherOperation()
#else
extern "C" PROVIDER_EXPORT int CounterCloses()
#endif
{
    return 23;
}
