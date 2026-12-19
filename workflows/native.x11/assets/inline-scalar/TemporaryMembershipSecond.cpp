// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#define None 0L
#define Success 0
#define Status int
#include "TemporaryMembership.h"

bool secondUnit(const laboratory::Membership& value)
{
    return value.contains(laboratory::Channel{63}) && value.present(laboratory::Port{7});
}
