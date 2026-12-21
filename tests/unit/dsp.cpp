#include "dsp/dsp.hpp"
#include "dsp/gain.hpp"
#include <stdexcept>

using namespace vstmic;
static double response(Biquad filter, double hz, int channel) {
    double energy = 0;
    for (unsigned i = 0; i < 48000; ++i) {
        float frame[2]{};
        frame[channel] = float(std::sin(i * 2 * std::numbers::pi * hz / rate));
        filter.apply(frame, 1);
        if (frame[1-channel] != 0) throw std::runtime_error("Channel leakage");
        if (i >= 24000) energy += frame[channel] * frame[channel];
    }
    return 10 * std::log10(energy / 12000);
}

static int checkChannel(int channel) {
    if (!(response(Biquad::highPass(80), 20, channel) < -23)) return 1;
    if (!(std::abs(response(Biquad::highPass(80), 1000, channel)) < 0.01)) return 2;
    if (!(std::abs(response(Biquad::highShelf(7500, -3), 18000, channel) + 3) < 0.1)) return 3;
    if (!(std::abs(response(Biquad::highShelf(7500, -3), 300, channel)) < 0.01)) return 4;

    Settings settings;
    settings.thresholdDb = -20;
    settings.ratio = 2;
    Compressor comp(settings);
    float block[2]{};
    for (int i = 0; i < 48000; ++i) {
        block[channel] = 1;
        block[1-channel] = -0.5f;
        comp.apply(block, 1);
    }
    if (std::abs(block[channel] - 0.316228f) > 0.0001f || block[1-channel] != -block[channel]/2) return 6;
    for (int i = 0; i < 48000; ++i) {
        block[channel] = 0.01f;
        block[1-channel] = 0;
        comp.apply(block, 1);
    }
    if (block[channel] != 0.01f) return 7;
    return 0;
}

int main() {
    for (int channel : {0, 1})
        if (int result = checkChannel(channel)) return result;

    Gain gain;
    auto ramp = [&](int dbTenths, float midpoint, float endpoint) {
        float pair[]{1, -1, 1, -1};
        gain.apply(pair, 2, dbTenths);
        return std::abs(pair[0] - midpoint) < 0.001f && std::abs(pair[1] + midpoint) < 0.001f &&
               std::abs(pair[2] - endpoint) < 0.001f && std::abs(pair[3] + endpoint) < 0.001f;
    };
    if (!ramp(-200, 0.55f, 0.1f)) return 9;
    if (!ramp(0, 0.55f, 1.f) || !ramp(0, 1.f, 1.f)) return 10;
    return 0;
}
