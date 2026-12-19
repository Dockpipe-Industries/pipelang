// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <pipelang/model/cancellation.hpp>
#include <array>
#include <string>
#include <vector>

class TemporaryValueContext {
public:
    struct Cell {
        int identifier = 0;
        double weight = 0;
        bool operator==(const Cell&) const = default;
    };
    struct Batch {
        std::vector<Cell> cells;
        int total = 0;
    };

    bool Append(int identifier, const double& weight, double* accepted);
    bool Effect(int identifier, double weight, double* accepted);
    bool AppendToken(int identifier, double weight, const pipelang::model::CancellationToken& token, double* accepted);
    bool Clear();
    bool NoChange();
    bool Replace(const Batch& replacement);
    bool BadCount(double* accepted);
    bool BadInteger(double* accepted);
    bool BadOutput(int* accepted);
    const std::vector<Cell>& cells() const { return m_cells; }
    int total() const { return m_total; }
    const std::string& error() const { return m_error; }

    double* firstWeight() { return &m_cells.front().weight; }

private:
    std::vector<Cell> m_cells;
    int m_total = 0;
    std::string m_error;
#if defined(TEMPORARY_LARGE_CONTEXT)
    std::array<unsigned char,65536> m_padding{};
#endif
};
