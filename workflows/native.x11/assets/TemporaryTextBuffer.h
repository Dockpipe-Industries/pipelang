// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

struct Context;

extern "C" int Fill(int mode, char* data, int capacity, unsigned long* marker, Context* context);
inline constexpr unsigned long EmptyTag = 0;
