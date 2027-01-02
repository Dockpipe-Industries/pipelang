// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Collection.h"
#include <nlohmann/json.hpp>

namespace {
std::string folded(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return text;
}

struct Observation {
    std::string target, test, outcome, detail, proof, searchable;
    int status = 0;

    explicit Observation(const nlohmann::json& row)
        : target(row.at(projection().fields[2])), test(row.at(projection().fields[3])), outcome(row.at(projection().fields[4])),
          detail(row.value(projection().fields[5], "")) {
        for (int i = 1; i < 6; ++i)
            if (outcome == projection().states[i])
                status = i;
        if (row.contains(projection().fields[6])) {
            for (const auto& part : row.at(projection().fields[6])) {
                if (!proof.empty())
                    proof += "\n\n";
                proof += part.at(projection().fields[7]).get<std::string>() + "\n" + part.at(projection().fields[8]).get<std::string>();
            }
        }
        searchable = folded(target + " " + test + " " + outcome + " " + detail + " " + proof);
    }
};
}
