#pragma once
#include <algorithm>
#include <cmath>

namespace vstmic {
class PeakMeter {
    float peak = 0;
public:
    static constexpr unsigned interval = 3840; // 80 ms at 48 kHz

    void observe(const float* stereo, unsigned frames) {
        for (unsigned i = 0; i < frames * 2; ++i)
            peak = std::max(peak, std::abs(stereo[i]));
    }
    float amplitude() const { return peak; }
    long readAndResetDb() {
        auto db = peak < 0.00001585f ? -96L : std::lround(20 * std::log10(peak));
        peak = 0;
        return db;
    }
};
}
