// Storage, scalar math and draw callbacks shared by compiled collection controls.
int PVScale(int value, int length, int range) {
    if (range <= 0)
        return 0;
    return int(std::int64_t(value) * length / range);
}

int PVDifference(int first, int second) {
    return first - second;
}

int PVMatchesFilter(Frame* frame, int index) {
    return frame->filterValue.empty() || frame->filterValue == frame->observations[index].outcome;
}

int PVMatchesQuery(Frame* frame, int index) {
    return frame->observations[index].searchable.find(frame->query) != std::string::npos;
}

int PVPriority(Frame* frame, int index) {
    return projection().priorities[frame->observations[index].status];
}

int PVIntern(Frame* frame, int axis, int index) {
    const auto& item = frame->observations[index];
    const auto& label = axis ? item.test : item.target;
    auto& table = frame->axes[axis];
    auto& labels = axis ? frame->tests : frame->targets;
    auto [position, inserted] = table.emplace(label, int(labels.size()));
    if (inserted)
        labels.push_back(label);
    return position->second;
}

void PVAppend(Frame* frame, int index, int row, int column) {
    frame->visible.push_back(index);
    frame->cells[{row, column}] = index;
}

void PVCandidate(Frame* frame, int index, int pinned) {
    frame->candidate = index;
    frame->pinned = pinned;
}

int PVHit(Frame* frame, int index, int x, int y) {
    const auto& hit = frame->hits[index];
    return hit.bounds.contains(x, y) ? hit.control : -1;
}

void PVPreview(Frame* frame, int index, int click) {
    frame->preview = frame->hits[index].observation;
    if (click)
        frame->select(frame->preview);
}

void PVHorizontal(Frame* frame, int value) {
    frame->offsetX = value;
}

void PVOffset(Frame* frame, int horizontal, int vertical) {
    frame->offsetX = horizontal;
    frame->offsetY = vertical;
}

void PVClip(Frame* frame, int x, int y, int width, int height) {
    frame->surface.clip = {x, y, width, height};
}

void PVGridBand(Frame* frame, int x, int y, int width, int height, int role, int index) {
    auto& surface = frame->surface;
    KitCanvas canvas{surface, {x, y, width, height}};
    if (role == 0)
        canvas.captions[0] = projection().captions[3];
    else if (role == 1)
        canvas.captions[0] = std::to_string(index + 1);
    else if (role == 2 && !frame->list)
        canvas.captions[0] = frame->targets[index];
    else if (role == 5)
        canvas.captions[0] = projection().captions[4];
    surface.check(kit_GridBand(surface.owner, &canvas, width, height, role, frame->list, index % 2, -1, 0, 0));
}

void PVGrid(Frame* frame, int rows, int columns, int pitch, int rowHeight, int dx, int dy) {
    auto& surface = frame->surface;
    const auto viewport = surface.clip;
    const auto selected = frame->form.model.snapshot().Selected;
    KitCanvas canvas{surface, viewport};
    canvas.visit = [&](int row, int column, Rect cell) {
        int index;
        if (frame->list) {
            index = frame->visible[row];
        } else {
            auto it = frame->cells.find({row, column});
            if (it == frame->cells.end()) {
                PVGridBand(frame, cell.x, cell.y, cell.w, cell.h, 3, 0);
                return;
            }
            index = it->second;
        }
        const auto& item = frame->observations[index];
        KitCanvas status{surface, cell};
        status.colors[2] = projection().colors[item.status];
        status.captions[0] = item.target;
        status.captions[1] = item.test;
        surface.check(kit_GridBand(surface.owner, &status, cell.w, cell.h, 3, frame->list, 0,
                                   projection().marks[item.status], frame->preview == index, index == selected));
        frame->hits.push_back({cell, 13, index});
    };
    surface.check(kit_MatrixGrid(surface.owner, &canvas, rows, columns, pitch, rowHeight, dx, dy,
                                 viewport.w, viewport.h));
}

void PVCard(Frame* frame, int part, int index, int x, int y, int width, int height, int alternate) {
    KitCanvas canvas{frame->surface, {x, y, width, height}};
    if (part == 0) {
        canvas.captions[0] = frame->heading;
        canvas.captions[1] = frame->form.model.snapshot().Project;
    } else if (part == 1) {
        const auto& row = frame->observations[index];
        canvas.captions[0] = row.test;
        canvas.captions[1] = row.outcome;
        canvas.colors[2] = projection().colors[row.status];
    } else {
        canvas.captions[0] = frame->emptyCaption;
    }
    frame->surface.check(kit_SummaryCard(frame->surface.owner, &canvas, width, height, part, alternate));
}
