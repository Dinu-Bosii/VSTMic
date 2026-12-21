#include "audio/buffer.hpp"
int main() {
    Buffer timeline(4);
    float dry[8]{1,1,1,1,1,1,1,1}, wet[8]{2,2,2,2,2,2,2,2}, out[8]{};
    timeline.push(dry, 4, 2);
    if (!timeline.complete(0, wet, 4)) return 5;
    timeline.render(out, 1, 2);
    if (out[0] != 2 || timeline.complete(0, wet, 4)) return 6;
    timeline.render(out, 1, 2, true);
    if (out[0] >= 2 || out[0] <= 1) return 7; // bypass fade has started
    Buffer delayed(5);
    float frames[10]{1,1,2,2,3,3,4,4,5,5};
    delayed.push(frames, 5, 2);
    if (!delayed.complete(0, frames, 2, 2)) return 8;
    delayed.render(out, 4, 2);
    if (out[4] != 1 || out[6] != 2 || delayed.fallback != 2) return 9;
    Buffer b;
    float samples[1920]{};
    for (int i = 0; i < 960; ++i) samples[2*i] = 0.5f;
    b.push(samples, 960, 2);
    b.render(samples, 480, 2);
    for (int i = 0; i < 960; ++i) if (samples[i] != 0.25f) return 1;
    std::fill_n(samples, 1920, -1.f);
    b.render(samples, 960, 2);
    if (b.underruns != 1) return 2;
    for (int i = 960; i < 1920; ++i) if (samples[i] != 0) return 10;
    b.push(nullptr, 6000, 2);
    b.render(samples, 960, 2);
    for (float sample : samples) if (sample != 0) return 3;
    return b.drops == 1201 ? 0 : 4;
}
