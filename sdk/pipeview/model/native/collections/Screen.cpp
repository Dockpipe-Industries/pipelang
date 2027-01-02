#include "Screen.h"
#include "Collection.h"
#include "Canvas.h"
#include "Frame.h"
#include <algorithm>
#include <map>
#include "FieldEdit.h"
#include "LogBuffer.h"
#include <nlohmann/json.hpp>
#define PIPELANG_NATIVE_FORM_MAIN
#define PIPELANG_FORM_PORTABLE
#define main pipeview_application_main
#include <ModelView.hpp>
#undef main

void BindField(Collection* model, int slot, const char* key) {
    model->fields.at(slot) = key;
}

void BindState(Collection* model, int slot, const char* value, int color, int mark, int priority) {
    model->states.at(slot) = value;
    model->colors.at(slot) = color;
    model->marks.at(slot) = mark;
    model->priorities.at(slot) = priority;
}

void BindText(Collection* model, int slot, const char* value) {
    model->captions.at(slot) = value;
}

void BindSession(Collection* model, const char* action) {
    model->session = action;
}

void BindWidget(Collection* model, const char* name, const char* action) {
    model->widgets.emplace(name, action);
}

void BindCommands(Collection* model, const char* title, const char* load, const char* execute) {
    model->title = title;
    model->load = load;
    model->execute = execute;
}

const Collection& projection() {
    static const Collection model = [] {
        Collection value;
        if (app_Projection(FormOwner(), &value))
            throw std::runtime_error("Invalid PipeView collection descriptor");
        return value;
    }();
    return model;
}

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

struct Hit {
    Rect bounds;
    int control;
    int observation = -1;
};

void checked(const pipelang::model::Result<void, std::string>& result) {
    if (!result.is_success())
        throw std::runtime_error("PipeView state transition failed");
}
}

namespace {
thread_local PipeViewForm* activeForm = nullptr;
}

struct Frame {
    std::unique_ptr<PipeViewForm> embedded;
    PipeViewForm& form;

    explicit Frame(PipeViewForm* application)
        : embedded(application ? nullptr : std::make_unique<PipeViewForm>()),
          form(application ? *application : *embedded) {}

    Pixels surface;
    std::string path;
    std::string error;
    std::vector<Observation> observations;
    std::vector<std::string> targets, tests;
    std::vector<int> visible;
    std::map<std::string, int> axes[2];
    std::string query, filterValue;
    int candidate = -1;
    bool pinned = false;
    std::string heading, emptyCaption;
    bool card = false;
    bool list = false;
    std::map<std::pair<int, int>, int> cells;
    std::array<int, 6> totals{};
    std::vector<Hit> hits;
    std::vector<int> controls;
    Rect grid{}, log{};
    int mouseX = -1, mouseY = -1;
    int focus = -1, preview = -1;
    int offsetX = 0, offsetY = 0, logOffset = 0;
    int menu = 0;
    std::int64_t sequence = 0;
    std::string labels[30];
    bool selected[30]{};
    Ink accent = projection().colors[0];

    void select(int index) {
        logOffset = 0;
        if (index < 0) {
            checked(form.model.Select(-1, ""));
            return;
        }
        const auto& row = observations.at(index);
        checked(form.model.Select(index, row.proof.empty() ? row.detail : row.proof));
    }

    void filter() {
        const auto state = form.model.snapshot();
        query = folded(state.Query);
        filterValue = state.Filter;
        offsetX = offsetY = 0;
        preview = -1;
        visible.clear();
        targets.clear();
        tests.clear();
        cells.clear();
        axes[0].clear();
        axes[1].clear();
        candidate = -1;
        pinned = false;
        const int size = int(observations.size());
        for (int first = 0; first < size; first += 256) {
            const int end = std::min(first + 256, size);
            if (pv_Selection(FormOwner(), this, first, end, int(state.Selected), candidate, pinned))
                throw std::runtime_error("PipeView collection reduction failed");
        }
        if (!pinned)
            select(candidate);
        const auto count = std::to_string(visible.size()) + " of " + std::to_string(observations.size()) + projection().captions[2];
        checked(form.model.Show(state.Project, count, std::to_string(targets.size()) + projection().captions[0] +
                                std::to_string(tests.size()) + projection().captions[1] + count));
    }

    int popup() const {
        const auto state = form.model.snapshot();
        if (state.Confirm)
            return 3;
        if (state.Details)
            return 2;
        return state.Entries ? 1 : 0;
    }

    void prepare() {
        const auto state = form.model.snapshot();
        menu = popup();
        if (FormCount() != 20)
            throw std::runtime_error("Unexpected report form layout");
        for (int i = 0; i < FormCount(); ++i) {
            char caption[1024]{};
            if (FormText(&form, i, i == 12 && !state.Query.empty(), caption, sizeof(caption)) == 0)
                labels[i] = caption;
        }
        if (state.InspectOnly)
            labels[2] = labels[16];
        if (state.Busy)
            labels[3] = projection().captions[15];
        for (int i = 0; i < 6; ++i)
            selected[i + 4] = projection().states[i] == state.Filter;
        selected[10] = !state.ListMode;
        selected[11] = state.ListMode;
        labels[20] = projection().captions[5];
        labels[21] = error.empty() ? state.Summary : error;
        labels[22] = projection().captions[6];
        labels[23] = projection().captions[4];
        labels[24].clear();
        labels[25].clear();
        const int index = preview >= 0 ? preview : int(state.Selected);
        if (index >= 0) {
            const auto& item = observations[index];
            accent = projection().colors[item.status];
            labels[23] = item.test;
            auto status = item.outcome;
            for (auto& c : status)
                if (c >= 'a' && c <= 'z')
                    c -= 'a' - 'A';
            labels[24] = item.target + "   /   " + status;
            labels[25] = item.detail;
            if (preview >= 0)
                labels[14] = item.proof.empty() ? item.detail : item.proof;
            else
                labels[14] = state.Evidence;
        }
        selected[16] = state.InspectOnly;
        selected[17] = !state.InspectOnly;
        labels[26] = state.Confirm ? projection().captions[9] : projection().captions[10];
        labels[27] = state.Project;
        labels[28] = path;
        labels[29] = state.Confirm ? projection().captions[11] : state.Summary;
        if (state.Confirm)
            labels[19] = projection().captions[13];
    }

    void dispatch(int key, int control) {
        const int action = app_ReportInput(FormOwner(), this, key, control, &controls, popup());
        if (action < 0)
            throw std::runtime_error("PipeView command failed");
        if (action == 2)
            edit("\b");
        else if (action == 1)
            filter();
    }

    void edit(const std::string& input) {
        auto text = form.model.snapshot().Query;
        const int status = pv_SessionEdit(FormOwner(), &text, &input, 512);
        if (status == 1)
            return;
        if (status != 0)
            throw std::runtime_error("PipeView text edit failed");
        checked(form.model.Search(text));
        filter();
    }

    void drawGrid(Rect bounds);
    void drawLog(Rect bounds);
};

void PVFocus(Frame* frame, int control) {
    frame->focus = control;
}

int PVInvoke(Frame* frame, int control) {
    if (FormChange(&frame->form, control, 0))
        return -1;
    return frame->popup();
}

void PVPanel(Frame* frame, double x, double y, double w, double h, double radius, int role) {
    Rect bounds{int(x), int(y), int(w), int(h)};
    if (role == 1) {
        frame->hits.clear();
        frame->controls.clear();
    }
    KitCanvas canvas{frame->surface, bounds};
    frame->surface.check(kit_Panel(FormOwner(), &canvas, w, h, radius, role));
}

void PVLabel(Frame* frame, int index, double x, double y, double w, int size, int face, int ink) {
    KitCanvas canvas{frame->surface, {int(x), int(y), int(w), size + 5}};
    canvas.colors[2] = frame->accent;
    canvas.captions[0] = frame->labels[index];
    KitCaption(&canvas, 0, 0, 0, w, size, face, ink, 0);
}

void PVControl(Frame* frame, int index, double x, double y, double w, double h, int style) {
    Rect rect{int(std::round(x)), int(y), int(std::round(w)), int(h)};
    KitCanvas canvas{frame->surface, rect};
    canvas.captions[0] = frame->labels[index];
    if (style == 3) {
        canvas.colors[2] = projection().colors[index - 4];
        canvas.captions[1] = std::to_string(frame->totals[index - 4]);
    }
    if (style == 5 && frame->form.model.snapshot().Query.empty())
        canvas.colors[1] = 0x8e9db5;
    frame->hits.push_back({rect, index});
    frame->controls.push_back(index);
    bool hover = rect.contains(frame->mouseX, frame->mouseY) && (!frame->menu || index >= 16);
    kit_Control(FormOwner(), &canvas, rect.w, rect.h, style, frame->selected[index], hover, index == frame->focus);
}

#include "CollectionBindings.inc"

void Frame::drawGrid(Rect bounds) {
    grid = bounds;
    list = form.model.snapshot().ListMode;
    const int rows = int(list ? visible.size() : targets.size());
    const int columns = list ? 1 : int(tests.size());
    const auto original = surface.clip;
    surface.check(kit_GridViewport(surface.owner, this, bounds.x, bounds.y, bounds.w, bounds.h,
                                   rows, columns, list, offsetX, offsetY));
    surface.clip = original;
}

void Frame::drawLog(Rect bounds) {
    log = bounds;
    PVPanel(this, bounds.x, bounds.y, bounds.w, bounds.h, 12, 4);
    const Rect content{bounds.x + 12, bounds.y, bounds.w - 24, bounds.h};
    LogBuffer buffer{surface, content, logOffset, labels[14], {}};
    buffer.draw(bounds.inset(10), 0, 1);
}

void PVRegion(Frame* frame, int index, double x, double y, double w, double h) {
    Rect bounds{int(x), int(y), int(w), int(h)};
    if (index == 13)
        frame->drawGrid(bounds);
    else
        frame->drawLog(bounds);
}

Screen::Screen(std::string path) : frame(std::make_unique<Frame>(activeForm)) {
    FormSetDark(&frame->form, 1);
    frame->path = std::move(path);
}

Screen::~Screen() = default;

void Screen::load(const std::string& report) {
    const auto data = nlohmann::json::parse(report);
    if (data.at("schema") != 1 || !data.at(projection().fields[1]).is_array())
        throw std::runtime_error("Unsupported data document");
    std::vector<Observation> rows;
    std::array<int, 6> counts{};
    if (data.at(projection().fields[1]).size() > 1000000)
        throw std::runtime_error("Collection exceeds the native matrix capacity");
    for (const auto& value : data.at(projection().fields[1])) {
        auto& item = rows.emplace_back(value);
        ++counts[0];
        if (item.status)
            ++counts[item.status];
    }
    auto& model = frame->form.model;
    checked(model.Show(data.at(projection().fields[0]).get<std::string>(), "", ""));
    checked(model.Complete());
    frame->observations = std::move(rows);
    frame->totals = counts;
    frame->heading = data.value("heading", "");
    frame->card = !frame->heading.empty();
    frame->emptyCaption = data.value("emptyCaption", "");
    frame->error.clear();
    frame->select(-1);
    frame->filter();
}

void Screen::failed(std::string message) {
    checked(frame->form.model.Complete());
    frame->error = std::move(message);
}

const Pixels& Screen::paint(int width, int height, int scale) {
    if (frame->card) {
        frame->surface.begin(FormOwner(), std::max(160, width), std::max(72, height), scale);
        std::fill(frame->surface.pixels.begin(), frame->surface.pixels.end(), 0xff101622u);
        frame->hits.clear();
        frame->surface.check(pv_Activity(FormOwner(), frame.get(), frame->surface.clip.w,
                                         frame->surface.clip.h, int(frame->observations.size())));
        if (frame->surface.error)
            throw std::runtime_error("PipeView activity rendering failed");
        return frame->surface;
    }
    frame->surface.begin(FormOwner(), std::max(560, width), std::max(520, height), scale);
    frame->hits.clear();
    frame->controls.clear();
    frame->prepare();
    if (layout_report(FormOwner(), frame.get(), frame->surface.clip.w, frame->surface.clip.h, frame->menu) || frame->surface.error)
        throw std::runtime_error("PipeView layout failed");
    return frame->surface;
}

void Screen::pointer(int x, int y, bool click) {
    if (frame->card)
        return;
    auto& f = *frame;
    f.mouseX = x;
    f.mouseY = y;
    f.preview = -1;
    const int size = int(f.hits.size());
    for (int first = 0; first < size; first += 256) {
        const int result = pv_Pointer(FormOwner(), &f, x, y, click, f.grid.x, f.grid.y,
                                      f.grid.w, f.grid.h, int(f.tests.size()), f.list, f.menu,
                                      first, std::min(size, first + 256));
        if (result < 0)
            throw std::runtime_error("PipeView pointer dispatch failed");
        if (result == 0)
            continue;
        if (click && result >= 2)
            f.dispatch(0, result - 2);
        return;
    }
    if (click)
        f.dispatch(0, -1);
}

void Screen::scroll(int dx, int dy) {
    if (frame->card)
        return;
    PVScroll(frame.get(), dx, dy);
}

void PVScroll(Frame* frame, int dx, int dy) {
    if (frame->menu)
        return;
    frame->preview = -1;
    if (frame->log.contains(frame->mouseX, frame->mouseY))
        frame->logOffset += dy;
    else {
        frame->offsetX += dx;
        frame->offsetY += dy;
    }
}

void Screen::key(int code) {
    if (frame->card)
        return;
    switch (code) {
    case SDLK_LEFT: code = 37; break;
    case SDLK_UP: code = 38; break;
    case SDLK_RIGHT: code = 39; break;
    case SDLK_DOWN: code = 40; break;
    case 8:
    case 9:
    case 13:
    case 27:
        break;
    default:
        return;
    }
    frame->dispatch(code, frame->focus);
}

void Screen::input(std::string text) {
    if (frame->card)
        return;
    if (frame->focus != 12 || frame->menu)
        return;
    frame->edit(text);
}

std::string Screen::intent() {
    const auto state = frame->form.model.snapshot();
    if (state.Sequence == frame->sequence)
        return {};
    frame->sequence = state.Sequence;
    return state.Intent;
}

std::string Screen::evidence() const {
    return frame->form.model.snapshot().Evidence;
}

std::string Screen::summary() const {
    if (frame->card) {
        std::string description = frame->heading;
        if (frame->observations.empty())
            description += "\n" + frame->emptyCaption;
        for (const auto& item : frame->observations)
            description += "\n" + item.test + " " + item.outcome;
        return description;
    }
    return frame->form.model.snapshot().Summary;
}

namespace {
thread_local const std::function<int()>* applicationLoop = nullptr;
}

extern "C" int pipelang_wayland_run(unsigned long owner, PipeViewForm* form) noexcept {
    if (!applicationLoop || owner != FormOwner())
        return 1;
    activeForm = form;
    try {
        const int status = (*applicationLoop)();
        activeForm = nullptr;
        return status;
    } catch (const std::exception& error) {
        activeForm = nullptr;
        SDL_Log("%s", error.what());
        return 1;
    }
}

int runPipeView(const std::function<int()>& loop) {
    applicationLoop = &loop;
    char dark[] = "--theme=dark";
    char* arguments[] = {nullptr, dark, nullptr};
    int result = pipeview_application_main(2, arguments);
    applicationLoop = nullptr;
    return result;
}
