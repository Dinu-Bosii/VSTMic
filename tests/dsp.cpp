#include <array>
#include "soak.hpp"
#include <charconv>
#include "audio/gain.hpp"
#include "engine/chain.hpp"
#include <iostream>

using namespace vstmic;
static double response(Biquad filter, double hz) {
    double energy = 0;
    for (unsigned i = 0; i < 48000; ++i) {
        float frame[2]{float(std::sin(i * 2 * std::numbers::pi * hz / rate)), 0};
        filter.apply(frame, 1);
        if (frame[1] != 0) throw std::runtime_error("Channel leakage");
        if (i >= 24000) energy += frame[0] * frame[0];
    }
    return 10 * std::log10(energy / 12000);
}

int main(int argc, char** argv) {
    winrt::init_apartment();
    if (argc != 1) {
        if (argc != 3 || std::string_view(argv[1]) != "--soak") return 64;
        std::string_view value(argv[2]);
        unsigned seconds = 0;
        auto parsed = std::from_chars(value.data(), value.data()+value.size(), seconds);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data()+value.size() ||
            seconds < 1 || seconds > 259200) return 64;
        return soak(seconds);
    }
    if (!(response(Biquad::highPass(80), 20) < -23)) return 1;
    if (!(std::abs(response(Biquad::highPass(80), 1000)) < 0.01)) return 2;
    if (!(std::abs(response(Biquad::highShelf(7500, -3), 18000) + 3) < 0.1)) return 3;
    if (!(std::abs(response(Biquad::highShelf(7500, -3), 300)) < 0.01)) return 4;

    auto settings = parseSettings(R"({"thresholdDb":-20,"ratio":2})");
    if (settings.stages.size() != 3 || settings.stages[0].kind != L"highpass" ||
        settings.stages[1].kind != L"shelf" || settings.stages[2].kind != L"compressor") return 5;
    Compressor comp(settings);
    float block[2]{};
    for (int i = 0; i < 48000; ++i) {
        block[0] = 1;
        block[1] = -0.5f;
        comp.apply(block, 1);
    }
    if (std::abs(block[0] - 0.316228f) > 0.0001f || block[1] != -block[0]/2) return 6;
    for (int i = 0; i < 48000; ++i) {
        block[0] = 0.01f;
        block[1] = 0;
        comp.apply(block, 1);
    }
    if (block[0] != 0.01f) return 7;
    for (auto bad : {"{", R"({"ratio":0})", R"({"ratio":"invalid"})", R"({"attackMs":-5})"}) {
        try { parseSettings(bad); return 8; }
        catch (const std::runtime_error&) {}
    }
    Gain gain;
    float pair[] = {1, -1, 1, -1};
    gain.apply(pair, 2, -200);
    if (std::abs(pair[0]-0.55f)>0.001f || std::abs(pair[3]+0.1f)>0.001f) return 9;
    gain.apply(pair, 2, 0);
    if (std::abs(pair[2]-0.1f)>0.001f) return 10;
    // Monitoring indices follow saved rows, even when disabled rows are skipped.
    State state{};
    settings.stages[0].enabled = false;
    settings.stages[1].params.shelfDb = 0;
    settings.stages[2].enabled = false;
    SignalChain chain(state, settings, true);
    std::array<float, 960> samples{};
    samples[1] = -0.5f;
    for (int i = 0; i < 8; ++i) chain.process(samples.data(), 480);
    if (state.stage[0].db != -96 || state.stage[1].db != -6 || state.stage[2].db != -96) return 11;
    state.mute = 1;
    for (int i = 0; i < 7; ++i) chain.process(samples.data(), 480);
    if (state.stage[1].db != -6) return 17;
    chain.process(samples.data(), 480);
    if (samples[1] != 0 || state.stage[1].db != -96) return 12;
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
    std::filesystem::remove(path);
    std::filesystem::remove(path.wstring() + L".bak");
    std::filesystem::remove(path.wstring() + L".invalid");
    return 0;
}

