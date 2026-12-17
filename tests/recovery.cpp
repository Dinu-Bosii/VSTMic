#include "engine/effect.hpp"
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

int wmain(int argc, wchar_t** argv) {
    if (argc == 3) {
        if (std::wstring_view(argv[2]) == L"slow") Sleep(5000);
        return simulate(argv[1]);
    }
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
