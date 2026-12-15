#include "audio/buffer.hpp"
int main() {
    Buffer b;
    float samples[1920]{};
    for (int i = 0; i < 960; ++i) samples[2*i] = 0.5f;
    b.push(samples, 960, 2);
    b.render(samples, 480, 2);
    for (int i = 0; i < 960; ++i) if (samples[i] != 0.25f) return 1;
    b.render(samples, 960, 2);
    if (b.underruns != 1 || samples[1919] != 0) return 2;
    b.push(nullptr, 6000, 2);
    b.render(samples, 960, 2);
    for (float sample : samples) if (sample != 0) return 3;
    return b.drops == 1201 ? 0 : 4;
}


