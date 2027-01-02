#pragma once
#include <array>
#include <map>
#include <string>

struct Collection {
    std::array<std::string, 9> fields;
    std::array<std::string, 16> captions;
    std::array<std::string, 6> states;
    std::array<int, 6> colors{};
    std::array<int, 6> marks{};
    std::array<int, 6> priorities{};
    std::map<std::string, std::string> widgets;
    std::string session;
    std::string title;
    std::string load;
    std::string execute;
};

extern "C" {
void BindField(Collection*, int, const char*);
void BindState(Collection*, int, const char*, int, int, int);
void BindText(Collection*, int, const char*);
void BindSession(Collection*, const char*);
void BindWidget(Collection*, const char*, const char*);
void BindCommands(Collection*, const char*, const char*, const char*);
int app_Projection(unsigned long, Collection*) noexcept;
}
const Collection& projection();
