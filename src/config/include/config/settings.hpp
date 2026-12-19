#pragma once
#include "config/parameters.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace vstmic {
struct Stage {
    std::wstring kind;
    std::wstring path;
    bool enabled = true;
    Settings params{};
    std::wstring id{};
};

struct Session {
    std::wstring input, output;
    double inputGain = 0, outputGain = 0;
    std::vector<Stage> stages;
};

Session parseSettings(std::string_view text);
std::string serializeSettings(const Session& session);
std::filesystem::path settingsPath();
Session readSettings(const std::filesystem::path& path);
Session loadSettings(const std::filesystem::path& path = settingsPath());
Session reviewSettings(const std::filesystem::path& path, bool& recovery);
void saveSettings(const std::filesystem::path& path, const std::string& text);
}
