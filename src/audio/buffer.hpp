#pragma once
#include <algorithm>
#include <array>
#include <cmath>

// Both WASAPI clients are serviced by one thread. Keep only recent mono frames.
class Buffer {
    std::array<float, 4800> data{};
    std::array<float, 4800> wet{};
    std::array<bool, 4800> ready{};
    size_t written = 0;
    size_t read = 0, count = 0;
    double phase = 0;
    bool primed = false;
    const size_t target;
public:
    explicit Buffer(size_t targetFrames = 960) : target(targetFrames) {}
    size_t drops = 0, underruns = 0;

    size_t fallback = 0;
    size_t position() const { return written; }

    // Only the I/O thread touches this ring. Never splice a late packet into
    // audio already played, or let a wrapped slot accept an old result.
    bool complete(size_t start, const float* stereo, size_t frames) {
        const auto age = written - start;
        if (age > count || age < frames) return false;
        for (size_t i = 0; i < frames; ++i) {
            auto slot = (start + i) % data.size();
            float sample = stereo[2*i]*0.5f + stereo[2*i+1]*0.5f;
            wet[slot] = sample;
            ready[slot] = std::isfinite(sample);
        }
        return true;
    }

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
            auto slot = written++ % data.size();
            data[slot] = sample;
            ready[slot] = false;
            ++count;
        }
    }

    void render(float* dst, size_t frames, size_t channels, bool bypass = false) {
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
                auto next = (read + 1) % data.size();
                if (!bypass && !ready[read]) ++fallback;
                auto value = [&](size_t i) { return !bypass && ready[i] ? wet[i] : data[i]; };
                sample = std::lerp(value(read), value(next), float(phase));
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

