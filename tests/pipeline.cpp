#include "audio/pipeline.hpp"
#include <thread>
#include <iostream>

int main() {
    vstmic::Pipeline<4, 2> queue;
    if (queue.submit(nullptr, 5) || queue.submit(nullptr, 0)) return 1;
    if (!queue.submit(nullptr, 4) || !queue.submit(nullptr, 4) || queue.submit(nullptr, 1)) return 2;
    auto transform = [](auto& data, unsigned frames) {
        for (unsigned i = 0; i < frames * 2; ++i) data[i] *= 2;
    };
    unsigned seen = 0;
    queue.drain([&](float*, unsigned) { ++seen; });
    if (seen || !queue.processOne(transform) || !queue.processOne(transform)) return 3;
    queue.drain([&](float* data, unsigned n) {
        if (n == 4 && data[0] == 0) ++seen;
    });
    if (seen != 2) return 4;
    std::jthread worker([&](std::stop_token stop) {
        while (!stop.stop_requested())
            if (!queue.processOne(transform)) std::this_thread::yield();
    });
    int sent = 0, received = 0;
    bool correct = true;
    while (received < 10000) {
        float frame[]{float(sent), 1.f};
        if (sent < 10000 && queue.submit(frame, 1)) ++sent;
        queue.drain([&](float* data, unsigned n) {
            if (n != 1 || data[0] != received+1.f || data[0] != data[1]) correct = false;
            ++received;
        });
    }
    return correct ? 0 : 5;
}
