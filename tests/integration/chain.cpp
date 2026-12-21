#include <windows.h>
#include <winrt/base.h>
#include <array>
#include <charconv>
#include "soak.hpp"

using namespace vstmic;
int main(int argc, char** argv) {
    winrt::init_apartment();
    if (argc != 1) {
        bool speech = argc == 4 && std::string_view(argv[1]) == "--speech";
        bool overnight = argc == 3 && std::string_view(argv[1]) == "--overnight";
        if (!speech && !overnight && (argc != 3 || std::string_view(argv[1]) != "--soak")) return 64;
        std::string_view value(argv[2]);
        unsigned seconds = 0;
        auto parsed = std::from_chars(value.data(), value.data()+value.size(), seconds);
        if (parsed.ec != std::errc{} || parsed.ptr != value.data()+value.size() ||
            seconds < 1 || seconds > 259200) return 64;
        return soak(seconds, speech ? argv[3] : nullptr, overnight);
    }
    using namespace std::chrono_literals;
    const auto submitted = SignalChain::Clock::now();
    if (SignalChain::remainingMs(submitted, submitted + 11ms) != 5 ||
        SignalChain::remainingMs(submitted, submitted + 15500us) != 1 ||
        SignalChain::remainingMs(submitted, submitted + 16ms) != 0 ||
        SignalChain::remainingMs(submitted, submitted + 24ms) != 0) return 18;
    auto settings = parseSettings("{}");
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
    for (int i = 0; i < 7; ++i) {
        samples.fill(-0.5f);
        chain.process(samples.data(), 480);
        for (auto sample : samples) if (sample != 0) return 20;
    }
    if (state.stage[1].db != -6) return 17;
    chain.process(samples.data(), 480);
    if (samples[1] != 0 || state.stage[1].db != -96) return 12;
    // A missing third-party effect must publish offline bypasses at its saved position.
    State offline{};
    settings.stages[1].kind = L"vst3";
    settings.stages[1].path = L"missing-diagnostics-test.vst3";
    settings.stages[2].enabled = true;
    settings.stages[2].params.ratio = 1;
    settings.stages[2].params.makeupDb = -20;
    SignalChain unavailable(offline, settings, true);
    for (int i = 0; i < 8; ++i) {
        samples.fill(-0.5f);
        unavailable.process(samples.data(), 480);
        for (auto sample : samples) if (!(std::abs(sample + 0.05f) < 0.00001f)) return 21;
    }
    if (offline.plugins[0].present || !offline.plugins[1].present || offline.plugins[2].present ||
        offline.plugins[1].offline != 8 || offline.plugins[1].processed || !offline.stage[1].fault)
        return 19;
    return 0;
}
