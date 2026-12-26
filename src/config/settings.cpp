#include "config/settings.hpp"
#include "config/snapshot_format.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>
#include <fstream>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace vstmic {
// Old configurations need repeatable IDs until their first save.
std::wstring legacyId(const Stage& stage, size_t position) {
    unsigned long long hash = 14695981039346656037ull;
    for (auto c : stage.path) hash = (hash ^ c) * 1099511628211ull;
    return std::to_wstring(hash) + L"-" + std::to_wstring(position);
}

namespace json = winrt::Windows::Data::Json;
void readParams(json::JsonObject const& json, Settings& s) {
    auto read = [&](const wchar_t* key, double& value, double lower, double upper) {
        if (!json.HasKey(key)) return;
        value = json.GetNamedNumber(key);
        if (!std::isfinite(value) || value < lower || value > upper)
            throw std::runtime_error("Out of range: " + winrt::to_string(winrt::hstring(key)));
    };
    for (const auto& field : fields)
        read(field.key, s.*field.value, field.low, field.high);
}

Session parseSettings(std::string_view text) {
    Session s;
    try {
        auto obj = json::JsonObject::Parse(winrt::to_hstring(text));
        if (!obj.HasKey(L"chain")) {
            // Import the original fixed setup once. New sessions use endpoint IDs and module paths.
            Settings legacy;
            readParams(obj, legacy);
            s.stages = {
                {L"highpass", {}, true, legacy},
                {L"shelf", {}, true, legacy}, {L"compressor", {}, true, legacy}
            };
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

void validateSession(const Session& s) {
    for (auto db : {s.inputGain, s.outputGain})
        if (!(db >= -60 && db <= 18)) throw std::runtime_error("Invalid gain");
    for (size_t i = 0; i < s.stages.size(); ++i) {
        const auto& stage = s.stages[i];
        if (stage.kind == L"vst3") {
            if (stage.id.empty() || stage.id.size() > 64 ||
                stage.id.find_first_not_of(L"0123456789abcdefABCDEF-") != std::wstring::npos)
                throw std::runtime_error("Invalid plugin instance ID");
            for (size_t j = 0; j < i; ++j)
                if (s.stages[j].id == stage.id)
                    throw std::runtime_error("Invalid plugin instance ID");
            std::filesystem::path file(stage.path);
            if (!file.is_absolute() || _wcsicmp(file.extension().c_str(), L".vst3") ||
                stage.path.find(L'"') != std::wstring::npos)
                throw std::runtime_error("Invalid VST3 module");
        } else if (stage.kind == L"highpass" || stage.kind == L"shelf" || stage.kind == L"compressor") {
            for (const auto& field : fields) {
                if (field.kind != stage.kind) continue;
                double v = stage.params.*field.value;
                if (!std::isfinite(v) || v < field.low || v > field.high)
                    throw std::runtime_error("Out of range: " + winrt::to_string(winrt::hstring(field.key)));
            }
        } else throw std::runtime_error("Unknown effect");
    }
}

std::string serializeSettings(const Session& s) {
    validateSession(s);
    using namespace winrt::Windows::Data::Json;
    auto gainDb = [](double db) { return db == 0 ? 0.0 : db; };
    JsonObject obj;
    obj.SetNamedValue(L"input", JsonValue::CreateStringValue(s.input));
    obj.SetNamedValue(L"output", JsonValue::CreateStringValue(s.output));
    obj.SetNamedValue(L"inputGain", JsonValue::CreateNumberValue(gainDb(s.inputGain)));
    obj.SetNamedValue(L"outputGain", JsonValue::CreateNumberValue(gainDb(s.outputGain)));
    JsonArray array;
    for (const auto& stage : s.stages) {
        JsonObject entry;
        entry.SetNamedValue(L"type", JsonValue::CreateStringValue(stage.kind));
        entry.SetNamedValue(L"enabled", JsonValue::CreateBooleanValue(stage.enabled));
        if (!stage.id.empty()) entry.SetNamedValue(L"id", JsonValue::CreateStringValue(stage.id));
        if (!stage.path.empty()) entry.SetNamedValue(L"path", JsonValue::CreateStringValue(stage.path));
        for (const auto& field : fields) {
            if (field.kind == stage.kind)
                entry.SetNamedValue(field.key, JsonValue::CreateNumberValue(stage.params.*field.value));
        }
        array.Append(entry);
    }
    obj.SetNamedValue(L"chain", array);
    return winrt::to_string(obj.Stringify());
}

std::filesystem::path settingsPath() {
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    return std::filesystem::path(exe).parent_path() / L"VSTMic.json";
}

Session readSettings(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open VSTMic.json");
    std::string text(std::istreambuf_iterator<char>{file}, {});
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    return parseSettings(text);
}

Session loadSettings(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path) && !std::filesystem::exists(path.wstring() + L".bak"))
        return parseSettings("{}");
    return readSettings(path);
}

// Recovery is a draft. Only the settings window can approve a routing change.
Session reviewSettings(const std::filesystem::path& path, bool& recovery) {
    recovery = false;
    try { return loadSettings(path); }
    catch (const std::runtime_error&) {
        recovery = true;
        return readSettings(path.wstring() + L".bak");
    }
}

void saveSettings(const std::filesystem::path& path, const std::string& text) {
    parseSettings(text);
    const auto temp = path.wstring() + L".tmp";
    const auto backup = path.wstring() + L".bak";
    constexpr DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    std::ofstream out(std::filesystem::path(temp), std::ios::binary | std::ios::trunc);
    out << text << '\n';
    out.close();
    if (!out) throw std::runtime_error("Cannot write settings");
    readSettings(temp);
    if (std::filesystem::exists(path)) {
        auto staging = backup + L".tmp";
        if (!CopyFileW(path.c_str(), staging.c_str(), FALSE))
            throw std::runtime_error("Cannot stage settings backup");
        bool valid = true;
        try { readSettings(staging); }
        catch (const std::runtime_error&) { valid = false; }
        // Keep a malformed original for diagnosis without displacing a valid backup.
        auto target = valid ? backup : path.wstring() + L".invalid";
        if (!MoveFileExW(staging.c_str(), target.c_str(), flags))
            throw std::runtime_error("Cannot preserve previous settings");
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), flags))
        throw std::runtime_error("Cannot replace settings");
}

std::filesystem::path pluginStateDir() {
    return settingsPath().parent_path() / L"PluginState";
}

namespace {
constexpr size_t presetStateLimit = size_t(snapshot::partLimit) * 2 + 16;
constexpr uintmax_t presetFileLimit = 256 * 1024 * 1024;

void validateSnapshot(const std::vector<unsigned char>& bytes) {
    using Header = snapshot::Header;
    if (bytes.size() < sizeof(Header)) throw std::runtime_error("Invalid plugin snapshot");
    Header h{};
    std::memcpy(&h, bytes.data(), sizeof h);
    if (!snapshot::validHeader(h))
        throw std::runtime_error("Invalid plugin snapshot header");
    size_t payload = size_t(h.processorBytes) + size_t(h.controllerBytes);
    if (bytes.size() != snapshot::expectedSize(h))
        throw std::runtime_error("Invalid plugin snapshot length");
    if (h.version == snapshot::currentVersion) {
        uint32_t stored{};
        std::memcpy(&stored, bytes.data() + sizeof(Header) + payload, sizeof stored);
        if (snapshot::fnv1a(snapshot::fnv1aSeed, bytes.data(), sizeof(Header) + payload) != stored)
            throw std::runtime_error("Plugin snapshot checksum mismatch");
    }
}

std::string encodeBase64(const std::vector<unsigned char>& bytes) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned v = unsigned(bytes[i]) << 16;
        if (i + 1 < bytes.size()) v |= unsigned(bytes[i + 1]) << 8;
        if (i + 2 < bytes.size()) v |= unsigned(bytes[i + 2]);
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back(i + 1 < bytes.size() ? table[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < bytes.size() ? table[v & 63] : '=');
    }
    return out;
}

std::vector<unsigned char> decodeBase64(std::string_view text) {
    if (text.size() % 4 != 0) throw std::runtime_error("Invalid base64 length");
    if ((text.size() / 4) * 3 > presetStateLimit + 2) throw std::runtime_error("Plugin state too large");
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<unsigned char> out;
    out.reserve((text.size() / 4) * 3);
    for (size_t i = 0; i < text.size(); i += 4) {
        int a = value(text[i]), b = value(text[i + 1]);
        bool pad2 = text[i + 2] == '=', pad3 = text[i + 3] == '=';
        if (a < 0 || b < 0 || (pad2 && !pad3)) throw std::runtime_error("Invalid base64");
        if ((pad2 || pad3) && i + 4 != text.size()) throw std::runtime_error("Invalid base64 padding");
        int c = pad2 ? 0 : value(text[i + 2]);
        int d = pad3 ? 0 : value(text[i + 3]);
        if (c < 0 || d < 0) throw std::runtime_error("Invalid base64");
        unsigned v = (unsigned(a) << 18) | (unsigned(b) << 12) | (unsigned(c) << 6) | unsigned(d);
        out.push_back(static_cast<unsigned char>((v >> 16) & 0xFF));
        if (!pad2) out.push_back(static_cast<unsigned char>((v >> 8) & 0xFF));
        if (!pad3) out.push_back(static_cast<unsigned char>(v & 0xFF));
        if (out.size() > presetStateLimit) throw std::runtime_error("Plugin state too large");
    }
    return out;
}
}

std::string serializePreset(const Session& s, const std::filesystem::path& stateDir) {
    using namespace winrt::Windows::Data::Json;
    auto gainDb = [](double db) { return db == 0 ? 0.0 : db; };
    JsonObject obj;
    obj.SetNamedValue(L"format", JsonValue::CreateStringValue(L"vstmic-preset"));
    obj.SetNamedValue(L"version", JsonValue::CreateNumberValue(1));
    obj.SetNamedValue(L"inputGain", JsonValue::CreateNumberValue(gainDb(s.inputGain)));
    obj.SetNamedValue(L"outputGain", JsonValue::CreateNumberValue(gainDb(s.outputGain)));
    JsonArray array;
    for (const auto& stage : s.stages) {
        JsonObject entry;
        entry.SetNamedValue(L"type", JsonValue::CreateStringValue(stage.kind));
        entry.SetNamedValue(L"enabled", JsonValue::CreateBooleanValue(stage.enabled));
        if (stage.kind == L"vst3") {
            auto plugin = std::filesystem::path(stage.path).filename().wstring();
            entry.SetNamedValue(L"plugin", JsonValue::CreateStringValue(plugin));
            if (!stage.id.empty() && !stateDir.empty()) {
                auto snap = stateDir / (stage.id + L".bin");
                std::error_code ec;
                if (std::filesystem::exists(snap, ec)) {
                    auto sz = std::filesystem::file_size(snap, ec);
                    if (ec || sz == 0 || sz > presetStateLimit)
                        throw std::runtime_error("Cannot read plugin snapshot");
                    std::ifstream in(snap, std::ios::binary);
                    std::vector<unsigned char> bytes(static_cast<size_t>(sz));
                    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz)))
                        throw std::runtime_error("Cannot read plugin snapshot");
                    validateSnapshot(bytes);
                    entry.SetNamedValue(L"state", JsonValue::CreateStringValue(winrt::to_hstring(encodeBase64(bytes))));
                }
            }
        } else {
            for (const auto& field : fields) {
                if (field.kind == stage.kind)
                    entry.SetNamedValue(field.key, JsonValue::CreateNumberValue(stage.params.*field.value));
            }
        }
        array.Append(entry);
    }
    obj.SetNamedValue(L"chain", array);
    auto text = winrt::to_string(obj.Stringify());
    parsePreset(text);
    return text;
}

Preset parsePreset(std::string_view text) {
    Preset preset;
    try {
        auto obj = json::JsonObject::Parse(winrt::to_hstring(text));
        if (obj.GetNamedString(L"format") != L"vstmic-preset" || obj.GetNamedNumber(L"version") != 1)
            throw std::runtime_error("Unsupported preset format");
        if (obj.HasKey(L"inputGain")) preset.inputGain = obj.GetNamedNumber(L"inputGain");
        if (obj.HasKey(L"outputGain")) preset.outputGain = obj.GetNamedNumber(L"outputGain");
        for (auto db : {preset.inputGain, preset.outputGain})
            if (!(db >= -60 && db <= 18)) throw std::runtime_error("Invalid gain");
        auto chain = obj.GetNamedArray(L"chain");
        if (chain.Size() > 256) throw std::runtime_error("Too many stages in preset");
        for (auto value : chain) {
            auto entry = value.GetObject();
            PresetStage item;
            item.stage.kind = std::wstring(entry.GetNamedString(L"type"));
            item.stage.enabled = entry.GetNamedBoolean(L"enabled", true);
            if (item.stage.kind == L"vst3") {
                auto plugin = std::wstring(entry.GetNamedString(L"plugin"));
                std::filesystem::path file(plugin);
                if (plugin.empty() || file.filename().wstring() != plugin ||
                    _wcsicmp(file.extension().c_str(), L".vst3") ||
                    plugin.find_first_of(L"\"/\\:") != std::wstring::npos)
                    throw std::runtime_error("Invalid VST3 plugin name");
                item.stage.path = std::move(plugin);
                if (entry.HasKey(L"state")) {
                    auto encoded = winrt::to_string(entry.GetNamedString(L"state"));
                    item.state = decodeBase64(encoded);
                    validateSnapshot(item.state);
                }
            } else if (item.stage.kind == L"highpass" || item.stage.kind == L"shelf" || item.stage.kind == L"compressor")
                readParams(entry, item.stage.params);
            else throw std::runtime_error("Unknown effect");
            preset.stages.push_back(std::move(item));
        }
    } catch (const winrt::hresult_error&) {
        throw std::runtime_error("Invalid JSON or field type in preset");
    }
    return preset;
}

void exportPreset(const std::filesystem::path& file, const Session& session, const std::filesystem::path& stateDir) {
    auto text = serializePreset(session, stateDir);
    auto temp = file.wstring() + L".tmp";
    std::error_code ec;
    try {
        std::ofstream out(std::filesystem::path(temp), std::ios::binary | std::ios::trunc);
        out << text << '\n';
        out.close();
        if (!out) throw std::runtime_error("Cannot write preset");
        constexpr DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
        if (!MoveFileExW(temp.c_str(), file.c_str(), flags))
            throw std::runtime_error("Cannot replace preset");
    } catch (...) {
        std::filesystem::remove(temp, ec);
        throw;
    }
}

Preset importPreset(const std::filesystem::path& file) {
    std::error_code ec;
    auto sz = std::filesystem::file_size(file, ec);
    if (ec || sz == 0 || sz > presetFileLimit) throw std::runtime_error("Invalid preset file size");
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open preset");
    std::string text(static_cast<size_t>(sz), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(sz))) throw std::runtime_error("Cannot read preset");
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    return parsePreset(text);
}
}
