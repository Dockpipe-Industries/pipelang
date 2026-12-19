#include "Model.hpp"

#include <iostream>
#include <string_view>

using button_example::Settings;

// The host passes the complete form body as one argument for POST only.
int main(int argc, char **argv)
{
    Settings settings;
    if (argc != 1) {
        if (argc != 2 || std::string_view(argv[1]) != "action=" + std::string(Settings::ControlId))
            return 2;

        const auto result = settings.Save();
        if (!result.is_success())
            return result.is_cancelled() ? 3 : 1;
    }

    // Only the fixed, source-owned ASCII constants below enter markup.
    std::cout << R"(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Settings</title>
<style>
body { color: #162338; background: white; }
button { background: #174ea6; color: white; border: none; padding: 1rem 3rem; font: bold 18px sans-serif; }
button:focus { outline: 3px solid currentColor; outline-offset: -6px; }
@media (prefers-color-scheme: dark) {
    body { color: white; background: #162338; }
    button { background: #a8ceff; color: #162338; }
}
</style>
<form method="post">
<button type="submit" name="action" id=")" << Settings::ControlId
              << "\" value=\"" << Settings::ControlId << "\">" << Settings::Label << "</button>\n"
              << "<output>Saves: " << settings.snapshot().Saves << "</output>\n</form>\n</html>\n";
    return std::cout ? 0 : 1;
}
