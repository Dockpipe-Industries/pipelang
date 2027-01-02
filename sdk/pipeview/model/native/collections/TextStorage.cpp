#include "LogBuffer.h"
#include <algorithm>

namespace {
int lineCount(std::string_view text) {
    const int breaks = int(std::count(text.begin(), text.end(), '\n'));
    return breaks + (!text.empty() && text.back() != '\n');
}

std::string_view takeLine(std::string_view& text) {
    const auto end = text.find('\n');
    const auto line = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return line;
}

std::vector<std::string_view> indexLines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty())
        lines.push_back(takeLine(text));
    return lines;
}
}

void LogBuffer::draw(Rect clip, int compare, int pixels) {
    const auto saved = surface.clip;
    surface.clip = clip;
    const bool trailing = current.empty() || current.back() == '\n';
    const int status = pv_LogViewport(surface.owner, this, lineCount(previous), lineCount(current),
                                      compare, pixels, bounds.h, offset, trailing);
    surface.clip = saved;
    surface.check(status);
}

int PVCompare(LogBuffer* log) {
    const auto left = indexLines(log->previous);
    const auto right = indexLines(log->current);
    KitCanvas canvas{log->surface, log->bounds};
    canvas.metric = [&](int a, int b) { return left.at(a) == right.at(b); };
    canvas.emitLine = [&](int row, int kind) {
        log->changes.emplace_back(kind, (kind == 1 ? left : right).at(row));
    };
    if (kit_DiffViewer(log->surface.owner, &canvas, int(left.size()), int(right.size())))
        return -1;
    return int(log->changes.size());
}

int PVRowKind(LogBuffer* log, int index) {
    return log->changes.at(index).first;
}

void PVLogOffset(LogBuffer* log, int offset) {
    log->offset = offset;
}

void PVLogLine(LogBuffer* log, int row, int y, int pitch, int color, const char* prefix) {
    const auto bounds = log->bounds;
    KitCanvas canvas{log->surface, {bounds.x, bounds.y + y, bounds.w, pitch}};
    auto& text = canvas.captions[0];
    text = prefix;
    if (row >= 0 && !log->changes.empty()) {
        text.append(log->changes.at(row).second);
    } else if (row >= 0) {
        // Plain output arrives in increasing row order. Skip hidden lines without copying them.
        while (log->cursor < row) {
            takeLine(log->current);
            ++log->cursor;
        }
        text.append(takeLine(log->current));
        ++log->cursor;
    }
    if (color)
        canvas.colors[1] = color;
    log->surface.check(kit_LogViewer(log->surface.owner, &canvas, bounds.w, pitch, 0, 0, 0));
}
