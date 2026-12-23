#include <windows.h>
#include <winrt/base.h>
#include "config/settings.hpp"
#include <fstream>

using namespace vstmic;
int main() {
    winrt::init_apartment();
    auto settings = parseSettings(R"({"thresholdDb":-20,"ratio":2})");
    if (!settings.input.empty() || !settings.output.empty()) return 17;
    if (settings.stages.size() != 3 || settings.stages[0].kind != L"highpass" ||
        settings.stages[1].kind != L"shelf" || settings.stages[2].kind != L"compressor") return 5;
    for (auto bad : {"{", R"({"ratio":0})", R"({"ratio":"invalid"})", R"({"attackMs":-5})"}) {
        try { parseSettings(bad); return 8; }
        catch (const std::runtime_error&) {}
    }
    for (auto bad : {
        R"({"input":"","output":"","chain":[{"type":"unknown"}]})",
        R"({"input":"","output":"","chain":[{"type":"vst3"}]})",
        R"({"input":"","output":"","chain":[{"type":"vst3","path":"C:/a.vst3","id":"../a"}]})",
        R"({"input":"","output":"","chain":[{"type":"vst3","path":"C:/a.vst3","id":"ab"},{"type":"vst3","path":"C:/b.vst3","id":"ab"}]})",
        R"({"input":"","output":"","chain":[],"inputGain":-61})",
        R"({"input":"","output":"","chain":[],"outputGain":19})"}) {
        try { parseSettings(bad); return 18; }
        catch (const std::runtime_error&) {}
    }
    auto legacy = parseSettings(serializeSettings(settings));
    if (legacy.stages.size() != 3 || legacy.stages[2].params.ratio != 2 ||
        legacy.stages[2].params.thresholdDb != -20) return 1;

    auto session = parseSettings(R"({
        "input":"mic \"A\"", "output":"cable", "inputGain":-4.5, "outputGain":2.5,
        "chain":[{"type":"vst3","path":"C:\\fx\\test.vst3","enabled":false},
                 {"type":"highpass","highPassHz":132},
                 {"type":"vst3","path":"C:\\fx\\test.vst3","id":"dead-beef"}]
    })");
    auto restored = parseSettings(serializeSettings(session));
    if (restored.input != L"mic \"A\"" || restored.output != L"cable" ||
        restored.inputGain != -4.5 || restored.outputGain != 2.5) return 2;
    const auto& chain = restored.stages;
    if (chain.size() != 3 || chain[0].enabled || chain[0].path != L"C:\\fx\\test.vst3" ||
        chain[0].id.empty() || chain[0].id != session.stages[0].id ||
        chain[1].kind != L"highpass" || chain[1].params.highPassHz != 132 ||
        chain[2].id != L"dead-beef" || !chain[2].enabled) return 3;
    session.stages.clear();
    if (!parseSettings(serializeSettings(session)).stages.empty()) return 4;

    auto path = std::filesystem::temp_directory_path() /
        (L"vstmic-settings-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
         std::to_wstring(GetTickCount64()) + L".json");
    auto first = R"({"input":"A","output":"B","chain":[],"inputGain":-5})";
    auto second = R"({"input":"C","output":"D","chain":[]})";
    saveSettings(path, first);
    saveSettings(path, second);
    bool recovery = false;
    if (reviewSettings(path, recovery).input != L"C" || recovery) return 13;
    std::ofstream(path) << "{";
    try { loadSettings(path); return 14; } catch (const std::runtime_error&) {}
    auto draft = reviewSettings(path, recovery);
    if (!recovery || draft.input != L"A" || draft.inputGain != -5) return 15;
    saveSettings(path, second);
    if (readSettings(path.wstring() + L".bak").input != L"A" ||
        reviewSettings(path, recovery).input != L"C" || recovery) return 16;
    {
        std::ifstream invalid(std::filesystem::path(path.wstring() + L".invalid"), std::ios::binary);
        if (invalid.get() != '{' || invalid.get() != EOF) return 19;
    }
    std::filesystem::remove(path);
    std::filesystem::remove(path.wstring() + L".bak");
    std::filesystem::remove(path.wstring() + L".invalid");

    // Preset export/import round-trip, privacy stripping, and validation.
    auto stateDir = std::filesystem::temp_directory_path() /
        (L"vstmic-state-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    std::filesystem::create_directories(stateDir);
    {
        struct Header { uint32_t version, proc, ctrl; } h{0x32534d56u, 4, 0};
        const unsigned char payload[4]{1, 2, 3, 4};
        uint32_t hash = 2166136261u;
        for (size_t i = 0; i < sizeof h; ++i) hash = (hash ^ reinterpret_cast<const unsigned char*>(&h)[i]) * 16777619u;
        for (auto b : payload) hash = (hash ^ b) * 16777619u;
        std::ofstream snap(stateDir / L"dead-beef.bin", std::ios::binary);
        snap.write(reinterpret_cast<const char*>(&h), sizeof h);
        snap.write(reinterpret_cast<const char*>(payload), sizeof payload);
        snap.write(reinterpret_cast<const char*>(&hash), sizeof hash);
    }
    auto presetFile = stateDir / L"share.vstmic.json";
    auto exportSession = parseSettings(R"({
        "input":"My Personal USB Mic", "output":"My Headphones", "inputGain":-3.5, "outputGain":1.5,
        "chain":[{"type":"highpass","highPassHz":95},
                 {"type":"vst3","path":"C:\\Users\\secret\\VST3\\Demo.vst3","id":"dead-beef","enabled":false}]
    })");
    exportPreset(presetFile, exportSession, stateDir);
    {
        std::ifstream in(presetFile, std::ios::binary);
        std::string raw(std::istreambuf_iterator<char>{in}, {});
        if (raw.find("My Personal USB Mic") != std::string::npos ||
            raw.find("My Headphones") != std::string::npos ||
            raw.find("secret") != std::string::npos ||
            raw.find("dead-beef") != std::string::npos) return 20;
    }
    auto imported = importPreset(presetFile);
    if (imported.inputGain != -3.5 || imported.outputGain != 1.5 || imported.stages.size() != 2 ||
        imported.stages[0].stage.kind != L"highpass" || imported.stages[0].stage.params.highPassHz != 95 ||
        imported.stages[1].stage.kind != L"vst3" || imported.stages[1].stage.enabled ||
        imported.stages[1].stage.path != L"Demo.vst3" || imported.stages[1].state.size() != 20 ||
        imported.stages[1].state[12] != 1 || imported.stages[1].state[15] != 4) return 21;
    for (auto bad : {
        R"({"format":"other","version":1,"chain":[]})",
        R"({"format":"vstmic-preset","version":2,"chain":[]})",
        R"({"format":"vstmic-preset","version":1,"chain":[{"type":"vst3","plugin":"..\\evil.vst3"}]})",
        R"({"format":"vstmic-preset","version":1,"chain":[{"type":"vst3","plugin":"C:\\evil.vst3"}]})",
        R"({"format":"vstmic-preset","version":1,"chain":[{"type":"vst3","plugin":"a.vst3","state":"!!!"}]})",
        R"({"format":"vstmic-preset","version":1,"chain":[{"type":"vst3","plugin":"a.vst3","state":"AAAA"}]})",
        R"({"format":"vstmic-preset","version":1,"inputGain":99,"chain":[]})"}) {
        try { parsePreset(bad); return 22; }
        catch (const std::runtime_error&) {}
    }
    std::filesystem::remove_all(stateDir);
    return 0;
}
