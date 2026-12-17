#include "engine/effect.hpp"
#include "audio/pipeline.hpp"
#include "audio/buffer.hpp"
using namespace vstmic;

// Simulate a worker which warms up normally and fails on a sentinel sample.
int simulate(const wchar_t* name) {
    Channel ipc(name, false);
    SetEvent(ipc.ready.value);
    while (WaitForSingleObject(ipc.request.value, 5000) == WAIT_OBJECT_0) {
        auto& b = *ipc.block;
        if (!b.frames) return 0;
        if (b.input[0] == -1) return 42;
        if (b.input[0] == -2) Sleep(3000);
        if (b.input[0] == -3) {
            Sleep(45);
            b.output[0] = b.output[1] = -1;
            SetEvent(ipc.ready.value);
            continue;
        }
        std::fill_n(b.output, b.frames * 2, 0.25f);
        SetEvent(ipc.ready.value);
    }
    return 1;
}

// Force the DSP thread to miss the playback deadline with two suspended
// workers. No hardware clock or assumptions about scheduler timing required.
int checkContinuity() {
    Effect first(L"mock", L"recovery_test.exe"), second(L"mock", L"recovery_test.exe");
    if (!first.waitUntilLoaded() || !second.waitUntilLoaded()) return 9;
    Pipeline<480> queue;
    Buffer ring(1440);
    float samples[960], rendered[960];
    for (int i = 0; i < 3; ++i) {
        std::fill_n(samples, 960, i == 0 ? -2.f : 0.125f);
        if (!queue.submit(samples, 480, ring.position())) return 10;
        ring.push(samples, 480, 2);
    }
    // Render while the submitted packet still belongs to DSP.
    Handle entered(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Handle release(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::jthread dsp([&] {
        queue.processOne([&](auto& packet, unsigned n) {
            SetEvent(entered.value);
            WaitForSingleObject(release.value, 1000);
            first.apply(packet.data(), n);
            second.apply(packet.data(), n);
        });
    });
    if (WaitForSingleObject(entered.value, 1000) != WAIT_OBJECT_0) return 11;
    ring.render(rendered, 480, 2);
    SetEvent(release.value);
    dsp.join();
    if (first.bypassed != 1 || second.bypassed != 1) return 12;
    if (ring.fallback != 480 || ring.underruns) return 13;
    for (float sample : rendered) if (sample != -2.f) return 14;
    bool discarded = false;
    queue.drain([&](float* data, unsigned n, size_t start) {
        discarded = !ring.complete(start, data, n);
    });
    if (!discarded) return 15;
    ring.push(samples, 480, 2);
    ring.render(rendered, 480, 2);
    for (float sample : rendered) if (sample != 0.125f) return 16;
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 3) {
        if (std::wstring_view(argv[2]) == L"slow") Sleep(5000);
        return simulate(argv[1]);
    }
    if (auto result = checkContinuity()) return result;
    auto before = GetTickCount64();
    {
        Effect slow(L"slow", L"recovery_test.exe");
        float dry[]{0.75f, 0.75f};
        Sleep(50);
        slow.apply(dry, 1);
        if (dry[0] != 0.75f || slow.bypassed != 1) return 5;
    }
    if (GetTickCount64() - before > 2000) return 6;
    Effect effect(L"mock", L"recovery_test.exe");
    if (!effect.waitUntilLoaded()) return 7;
    float dry[]{0.75f, 0.75f};
    effect.apply(dry, 1, 0);
    if (dry[0] != 0.75f || effect.bypassed != 1) return 8;
    for (float fault : {-3.f, -1.f, -2.f}) {
        float data[2]{fault, 0.4f};
        auto start = GetTickCount64();
        effect.apply(data, 1);
        if (GetTickCount64() - start > 100 || data[0] != fault || data[1] != 0.4f) return 1;
        data[0] = 0;
        while (data[0] != 0.25f) {
            if (GetTickCount64() - start > 2500) return 2;
            Sleep(20);
            effect.apply(data, 1);
            if (data[0] == -1) return 4;
        }
    }
    return effect.processed == 3 ? 0 : 3;
}
