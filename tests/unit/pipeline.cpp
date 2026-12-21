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
        if (queue.submit(packet, 4, ring.position()) != (i < 2)) return 9;
        ring.push(packet, 4, 2);
        ring.render(rendered, 4, 2);
        for (int j = 0; j < 8; ++j)
            if (rendered[j] != float(i + (j >= 2))) return 6;
        if (ring.underruns) return 8;
    }
    while (queue.processOne(transform)) {}
    unsigned replies = 0;
    bool stale = false;
    queue.drain([&](float* data, unsigned n, size_t start, unsigned) {
        stale |= start != 1 + 4 * replies++ || n != 4;
        stale |= ring.complete(start, data, n);
    });
    if (replies != 2 || stale || !ring.fallback) return 7;

    Buffer fresh(5);
    fresh.push(nullptr, 1, 2);
    float input[8]{1,1,1,1,1,1,1,1};
    if (!queue.submit(input, 4, fresh.position())) return 10;
    fresh.push(input, 4, 2);
    if (!queue.processOne(transform)) return 11;
    unsigned accepted = 0;
    replies = 0;
    queue.drain([&](float* data, unsigned n, size_t start, unsigned) {
        ++replies;
        if (start == 1 && n == 4 && fresh.complete(start, data, n)) ++accepted;
    });
    std::fill_n(rendered, 8, -1.f);
    fresh.render(rendered, 4, 2);
    if (replies != 1 || accepted != 1 || fresh.fallback != 1 || fresh.underruns) return 12;
    if (rendered[0] != 0 || rendered[1] != 0) return 13;
    for (int j = 2; j < 8; ++j)
        if (!(rendered[j] > 1 && rendered[j] <= 2)) return 14;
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
