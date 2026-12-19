// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#define RetainedFailure (-1)
extern "C" int RetainedAcquire(char *name);
extern "C" int RetainedClose(int handle);
extern "C" int RetainedRemove(const char *name);
extern "C" int RetainedMode(int handle);
extern "C" int RetainedBegin(const char *name);
