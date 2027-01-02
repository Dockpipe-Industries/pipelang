#pragma once
#include "Canvas.h"
#include <string_view>
#include <utility>

struct LogBuffer {
    Pixels& surface;
    Rect bounds;
    int& offset;
    std::string_view current;
    std::string_view previous;
    std::vector<std::pair<int, std::string_view>> changes;
    int cursor = 0;

    void draw(Rect clip, int compare, int pixels);
};

extern "C" {
int PVCompare(LogBuffer*);
int PVRowKind(LogBuffer*, int);
void PVLogOffset(LogBuffer*, int);
void PVLogLine(LogBuffer*, int, int, int, int, const char*);
int PVDifference(int, int);
int PVScale(int, int, int);
int pv_LogViewport(unsigned long, LogBuffer*, int, int, int, int, int, int, int) noexcept;
}
