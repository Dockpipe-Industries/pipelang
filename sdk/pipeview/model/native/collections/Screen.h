#pragma once
#include "PixelStorage.h"
#include <functional>

struct Frame;
class Screen {
public:
    explicit Screen(std::string projectPath);
    ~Screen();
    void load(const std::string& report);
    void failed(std::string message);
    const Pixels& paint(int width, int height, int scale);
    void pointer(int x, int y, bool click);
    void scroll(int dx, int dy);
    void key(int code);
    void input(std::string text);
    std::string intent();
    std::string evidence() const;
    std::string summary() const;

private:
    std::unique_ptr<Frame> frame;
};

int runPipeView(const std::function<int()>& loop);
