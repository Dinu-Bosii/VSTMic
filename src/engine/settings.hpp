#pragma once
#include "audio/dsp.hpp"
#include <windows.h>
#include <filesystem>
#include <vector>
#include <fstream>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace vstmic {
struct Stage {
    std::wstring kind;
    std::wstring path;
    bool enabled = true;
    Settings params{};
    std::wstring id{};
};

// Old configurations need repeatable IDs until their first save.
inline std::wstring legacyId(const Stage& stage, size_t position) {
    unsigned long long hash = 14695981039346656037ull;
    for (auto c : stage.path) hash = (hash ^ c) * 1099511628211ull;
    return std::to_wstring(hash) + L"-" + std::to_wstring(position);
}

struct Session : Settings {
    std::wstring input, output;
    double inputGain = 0, outputGain = 0;
    std::vector<Stage> stages;
};

namespace json = winrt::Windows::Data::Json;
inline void readParams(json::JsonObject const& json, Settings& s) {
    auto read = [&](const wchar_t* key, double& value, double lower, double upper) {
        if (!json.HasKey(key)) return;
        value = json.GetNamedNumber(key);
        if (!std::isfinite(value) || value < lower || value > upper)
            throw std::runtime_error("Out of range: " + winrt::to_string(winrt::hstring(key)));
    };
    read(L"highPassHz", s.highPassHz, 0, 500);
    read(L"shelfHz", s.shelfHz, 1000, 20000);
    read(L"shelfDb", s.shelfDb, -18, 0);
    read(L"thresholdDb", s.thresholdDb, -60, 0);
    read(L"ratio", s.ratio, 1, 20);
    read(L"attackMs", s.attackMs, 0.1, 200);
    read(L"releaseMs", s.releaseMs, 5, 2000);
    read(L"makeupDb", s.makeupDb, -24, 18);
}

inline Session parseSettings(std::string_view text) {
    Session s;
    try {
        auto obj = json::JsonObject::Parse(winrt::to_hstring(text));
        if (!obj.HasKey(L"chain")) {
            // Import the original fixed setup once. New sessions use endpoint IDs and module paths.
            readParams(obj, s);
            if (obj.HasKey(L"effectA")) s.effectA = obj.GetNamedBoolean(L"effectA");
            if (obj.HasKey(L"effectB")) s.effectB = obj.GetNamedBoolean(L"effectB");
            s.input = L"Example microphone";
            s.output = L"CABLE Input (VB-Audio Virtual Cable)";
            s.stages = {
                {L"highpass", {}, true, s},
                {L"vst3", LR"(C:\Program Files\Common Files\VST3\ExampleVendor\Effect A.vst3)", s.effectA},
                {L"vst3", LR"(C:\Program Files\Common Files\VST3\ExampleVendor\effectB.vst3)", s.effectB},
                {L"shelf", {}, true, s}, {L"compressor", {}, true, s}
            };
            for (size_t i = 0; i < s.stages.size(); ++i)
                if (s.stages[i].kind == L"vst3") s.stages[i].id = legacyId(s.stages[i], i);
            return s;
        }
        if (obj.HasKey(L"inputGain")) s.inputGain = obj.GetNamedNumber(L"inputGain");
        if (obj.HasKey(L"outputGain")) s.outputGain = obj.GetNamedNumber(L"outputGain");
        for (auto db : {s.inputGain, s.outputGain})
            if (!(db >= -60 && db <= 18)) throw std::runtime_error("Invalid gain");
        s.input = obj.GetNamedString(L"input");
        s.output = obj.GetNamedString(L"output");
        for (auto value : obj.GetNamedArray(L"chain")) {
            auto entry = value.GetObject();
            Stage stage{std::wstring(entry.GetNamedString(L"type")), {}};
            stage.enabled = entry.GetNamedBoolean(L"enabled", true);
            if (stage.kind == L"vst3") {
                stage.path = entry.GetNamedString(L"path");
                stage.id = entry.HasKey(L"id") ? std::wstring(entry.GetNamedString(L"id")) :
                           legacyId(stage, s.stages.size());
                if (stage.id.empty() || stage.id.size() > 64 ||
                    stage.id.find_first_not_of(L"0123456789abcdefABCDEF-") != std::wstring::npos ||
                    std::any_of(s.stages.begin(), s.stages.end(), [&](auto& old){return old.id == stage.id;}))
                    throw std::runtime_error("Invalid plugin instance ID");
                std::filesystem::path file(stage.path);
                if (!file.is_absolute() || _wcsicmp(file.extension().c_str(), L".vst3") ||
                    stage.path.find(L'"') != std::wstring::npos)
                    throw std::runtime_error("Invalid VST3 module");
            } else if (stage.kind == L"highpass" || stage.kind == L"shelf" || stage.kind == L"compressor")
                readParams(entry, stage.params);
            else throw std::runtime_error("Unknown effect");
            s.stages.push_back(std::move(stage));
        }
    } catch (const winrt::hresult_error&) {
        throw std::runtime_error("Invalid JSON or field type in VSTMic.json");
    }
    return s;
}

inline Session loadSettings() {
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    auto path = std::filesystem::path(exe).parent_path() / L"VSTMic.json";
    if (!std::filesystem::exists(path)) return parseSettings("{}");
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open VSTMic.json");
    std::string text(std::istreambuf_iterator<char>{file}, {});
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    return parseSettings(text);
}
}
