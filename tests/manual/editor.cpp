#include "engine/effect.hpp"
#include <iostream>

// Optional test with a real VST3 module. No WASAPI endpoints are opened.
int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 1;
    vstmic::Worker worker(argv[1], L"VSTMic.Plugin.exe");
    if (!worker.wait(30000)) return 2;
    auto hwnd = static_cast<HWND>(LongToHandle(worker.editor()));
    if (!IsWindow(hwnd)) return 3;
    float samples[960]{};
    for (int pass = 0; pass < 2; ++pass) {
        PostMessageW(hwnd, WM_APP+37, 0, 0);
        int visible = 0;
        for (int i = 0; i < 800; ++i) {
            if (!worker.processBlock(samples, 480, 1000)) return 4;
            visible = IsWindowVisible(hwnd) ? visible + 1 : 0;
            if (visible == 100) break;
            Sleep(10);
        }
        if (visible < 100) return 5;
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        for (int i = 0; i < 500 && IsWindowVisible(hwnd); ++i) Sleep(10);
        if (IsWindowVisible(hwnd)) return 6;
        if (!worker.processBlock(samples, 480, 1000)) return 7;
    }
    std::wcout << argv[1] << L" opened, closed and reopened while processing.\n";
}
