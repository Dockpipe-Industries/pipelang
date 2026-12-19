// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "TemporaryValueContext.h"

class TemporaryNestedContext {
public:
    struct Group {
        std::vector<TemporaryValueContext::Cell> cells;
        int total = 0;
    };

    bool Append(int identifier, double weight);
    const Group& group() const { return m_group; }
    const std::vector<int>& mirror() const { return m_mirror; }
    const std::string& error() const { return m_error; }
    void CorruptMirrorForFixture() { m_mirror.push_back(0); }

private:
    Group m_group;
    std::vector<int> m_mirror;
    std::string m_error;
};
