// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TemporaryValueContext.h"

class TemporaryCalculation {
public:
    bool Calculate(int mode, const pipelang::model::CancellationToken& token, int* accepted);

    int total() const { return m_total; }
    const std::string& error() const { return m_error; }

private:
    std::vector<TemporaryValueContext::Cell> m_cells;
    int m_total = 0;
    std::string m_error;
};
