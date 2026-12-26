// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#include "native_app_abi.hpp"

extern "C" int pipelang_native_v19_launch(const pipelang::native_app_v19::AsyncFunction*, int, char**);

int main(int argc, char** argv)
{
    return pipelang_native_v19_launch(&pipelang_native_v19_entry, argc, argv);
}
