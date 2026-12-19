// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once
struct Row {
    char label[8];
    unsigned revision;
};
extern "C" int queryRows(unsigned* count, Row* rows);
extern "C" void listRows(unsigned* count, Row* rows);

enum RowKind : unsigned {
    Ready = 7,
    TooLarge = 0x80000000u
};

struct EnumRow {
    RowKind kind;
};

extern "C" int fetchKinds(unsigned* count, EnumRow* rows);
