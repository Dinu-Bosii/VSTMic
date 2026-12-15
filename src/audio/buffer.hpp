#pragma once
#include <algorithm>
#include <array>
#include <cmath>

// Both WASAPI clients are serviced by one thread. Keep only recent mono frames.
class Buffer {
    std::array<float, 4800> data{};
    size_t read = 0, count = 0;
    double phase = 0;
    bool primed = false;
    const size_t target;
public:
    explicit Buffer(size_t targetFrames = 960) : target(targetFrames) {}
    size_t drops = 0, underruns = 0;

    void push(const float* src, size_t frames, size_t channels) {
        while (frames--) {
            float sample = 0;
            if (src) {
                for (size_t c = 0; c < channels; ++c) sample += *src++;
                sample /= float(channels);
            }
            if (count == data.size()) {
                read = (read + 1) % data.size();
                --count;
                ++drops;
            }
            data[(read + count++) % data.size()] = sample;
        }
    }

    void render(float* dst, size_t frames, size_t channels) {
        // Both streams request 48 kHz. Nudge the read rate for USB clock drift.

        if (count >= target) primed = true;
        const double step = 1 + std::clamp((double(count) - target) * 0.000001, -0.001, 0.001);
        for (size_t i = 0; i < frames; ++i) {
            float sample = 0;
            if (primed && count < 2) {
                primed = false;
                phase = 0;
                ++underruns;
            }
            if (primed) {
                sample = std::lerp(data[read], data[(read + 1) % data.size()], float(phase));
                phase += step;
                const auto advance = size_t(phase);
                phase -= advance;
                read = (read + advance) % data.size();
                count -= advance;
            }
            std::fill_n(dst, channels, sample);
            dst += channels;
        }
    }
};

