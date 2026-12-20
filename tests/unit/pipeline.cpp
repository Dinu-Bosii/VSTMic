#include "audio/pipeline.hpp"
#include "audio/buffer.hpp"
#include <thread>
#include <iostream>

int main() {
    vstmic::Pipeline<4, 2> queue;
    if (queue.submit(nullptr, 5) || queue.submit(nullptr, 0)) return 1;
    if (!queue.submit(nullptr, 4) || !queue.submit(nullptr, 4) || queue.submit(nullptr, 1)) return 2;
    auto transform = [](auto& data, unsigned frames, auto) {
        for (unsigned i = 0; i < frames * 2; ++i) data[i] *= 2;
        return 0u;
    };
    unsigned seen = 0;
    queue.drain([&](float*, unsigned, size_t, unsigned) { ++seen; });
    if (seen || !queue.processOne(transform) || !queue.processOne(transform)) return 3;
    queue.drain([&](float* data, unsigned n, size_t, unsigned) {
        if (n == 4 && data[0] == 0) ++seen;
    });
    if (seen != 2) return 4;
    // Freeze DSP across ring wrap and queue exhaustion. Dry audio must
    // still arrive in order, and neither stale reply may rewrite the ring.
    Buffer ring(5);
    ring.push(nullptr, 1, 2);
    float rendered[8]{};
    for (int i = 0; i < 1300; ++i) {
        float packet[8];
        std::fill_n(packet, 8, float(i+1));
        queue.submit(packet, 4, ring.position());
        ring.push(packet, 4, 2);
        ring.render(rendered, 4, 2);
        if (rendered[2] != float(i+1)) return 6;
        if (ring.underruns) return 8;
    }
    while (queue.processOne(transform)) {}
    bool stale = false;
    queue.drain([&](float* data, unsigned n, size_t start, unsigned) {
        stale |= ring.complete(start, data, n);
    });
    if (stale || !ring.fallback) return 7;
    std::jthread worker([&](std::stop_token stop) {
        while (!stop.stop_requested())
            if (!queue.processOne(transform)) std::this_thread::yield();
    });
    int sent = 0, received = 0;
    bool correct = true;
    while (received < 10000) {
        float frame[]{float(sent), 1.f};
        if (sent < 10000 && queue.submit(frame, 1)) ++sent;
        queue.drain([&](float* data, unsigned n, size_t, unsigned) {
            if (n != 1 || data[0] != received+1.f || data[0] != data[1]) correct = false;
            ++received;
        });
    }
    return correct ? 0 : 5;
}
