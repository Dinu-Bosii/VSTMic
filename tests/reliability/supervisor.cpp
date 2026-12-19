#include "tray/relaunch.hpp"
#include <string>
using namespace vstmic;

int wmain(int argc, wchar_t** argv) {
    constexpr auto cls = L"VSTMic.Test.Supervisor";
    if (argc == 3) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.lpszClassName = cls;
        wc.hInstance = GetModuleHandleW(nullptr);
        if (!RegisterClassW(&wc)) return 1;
        auto window = CreateWindowW(cls, argv[1], 0, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
        if (!window) return 2;
        if (std::wstring_view(argv[2]) == L"hang") {
            Sleep(8000);
            return 3;
        }
        MSG msg{};
        SetTimer(window, 1, 8000, nullptr);
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_APP) return 0;
            if (msg.message == WM_TIMER) return 4;
            DispatchMessageW(&msg);
        }
        return 5;
    }
    for (bool frozen : {false, true}) {
        auto title = std::to_wstring(GetCurrentProcessId()) + (frozen ? L"-hung" : L"-ok");
        auto command = L"\"" + std::wstring(argv[0]) + L"\" " + title + (frozen ? L" hang" : L" ok");
        PROCESS_INFORMATION pi{};
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        if (!CreateProcessW(argv[0], command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                            nullptr, nullptr, &startup, &pi)) return 6;
        Handle process(pi.hProcess), thread(pi.hThread);
        HWND window = nullptr;
        for (int i = 0; i < 200 && !window; ++i) {
            Sleep(10);
            window = FindWindowW(cls, title.c_str());
        }
        DWORD owner{};
        if (!window || !GetWindowThreadProcessId(window, &owner) || owner != pi.dwProcessId) return 7;
        unsigned confirmations = 0;
        auto result = reopenSupervisor(window, WM_APP, [&]{ ++confirmations; return false; }, 250);
        if (frozen) {
            if (result != Relaunch::declined || confirmations != 1 ||
                WaitForSingleObject(process.value, 0) != WAIT_TIMEOUT) return 8;
            result = reopenSupervisor(window, WM_APP, [&]{ ++confirmations; return true; }, 250);
            if (result != Relaunch::replace || confirmations != 2) return 9;
        } else if (result != Relaunch::forwarded || confirmations) return 10;
        if (WaitForSingleObject(process.value, 2000) != WAIT_OBJECT_0) return 11;
        DWORD code{};
        if (!GetExitCodeProcess(process.value, &code) || code != DWORD(frozen)) return 12;
    }
}
