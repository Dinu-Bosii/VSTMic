#include "audio/gain.hpp"
#include "engine/settings.hpp"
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

int main() {
    winrt::init_apartment();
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
    return 0;
}

