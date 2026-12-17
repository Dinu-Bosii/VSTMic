#pragma once
#include "plugin/channel.hpp"

namespace vstmic {
enum class Relaunch { forwarded, declined, replace, unavailable };

// The launcher retains the single-instance mutex handle throughout takeover.
// A stale HWND alone is never authority to stop a process.
template<class Confirm>
Relaunch reopenSupervisor(HWND window, UINT show, Confirm confirm, DWORD timeout = 1500) {
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || pid == GetCurrentProcessId())
        return Relaunch::unavailable;
    auto responds = [&] {
        DWORD_PTR reply{};
        return SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_BLOCK | SMTO_ERRORONEXIT,
                                   timeout, &reply) != 0;
    };
    auto forward = [&] {
        return PostMessageW(window, show, 0, 0) ? Relaunch::forwarded : Relaunch::unavailable;
    };
    if (responds()) return forward();
    HANDLE raw = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE,
                             FALSE, pid);
    if (!raw) return Relaunch::unavailable;
    Handle process(raw);
    wchar_t current[32768]{}, other[32768]{};
    DWORD length = 32768;
    DWORD ownLength = GetModuleFileNameW(nullptr, current, length);
    if (!ownLength || ownLength >= length ||
        !QueryFullProcessImageNameW(process.value, 0, other, &length) ||
        _wcsicmp(current, other) != 0) return Relaunch::unavailable;
    auto stillOwner = [&] {
        DWORD owner = 0;
        return GetWindowThreadProcessId(window, &owner) && owner == pid &&
               WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT;
    };
    if (!stillOwner()) return Relaunch::unavailable;
    if (responds()) return forward();
    if (!confirm()) return Relaunch::declined;
    if (!stillOwner()) return Relaunch::unavailable;
    if (responds()) return forward();
    if (!stillOwner() || !TerminateProcess(process.value, 1) ||
        WaitForSingleObject(process.value, 5000) != WAIT_OBJECT_0) return Relaunch::unavailable;
    return Relaunch::replace;
}
}
