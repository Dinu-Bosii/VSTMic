#pragma once
#include <algorithm>
#include <cmath>

namespace vstmic {
// Linear amplitude ramp over one packet prevents clicks when dragging the slider.
class Gain {
    float current = 1;
    int previous = 0;
public:
    void apply(float* stereo, unsigned frames, int tenths) {
        if (!frames) return;
        if (tenths == 0 && current == 1.f) {
            previous = 0;
            return;
        }
        float target = previous == tenths ? current :
            std::pow(10.f, float(std::clamp(tenths, -600, 180)) / 200.f);
        previous = tenths;
        const float delta = (target - current) / float(frames);
        for (unsigned i = 0; i < frames; ++i) {
            current += delta;
            stereo[2*i] *= current;
            stereo[2*i+1] *= current;
        }
        current = target;
    }
};
}
