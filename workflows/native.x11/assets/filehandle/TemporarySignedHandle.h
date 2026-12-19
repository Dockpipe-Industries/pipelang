// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#define SignedHandleFailure (-1)
extern "C" int AcquireSigned(char *name, int mode);
extern "C" int AcquireMutable(char *name);
extern "C" int ReleaseSigned(int descriptor);
extern "C" int InspectSigned(int descriptor);
extern "C" int ModifyName(char *name, int size);
