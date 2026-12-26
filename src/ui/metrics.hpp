#pragma once
#include "ipc/winutil.hpp"
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#include <string>

namespace {
// Low-frequency process-tree sampler run strictly on the UI thread (off the audio path).
class ProcessMetrics {
    struct SampleKey {
        DWORD pid;
        ULONGLONG created;
        bool operator==(const SampleKey&) const = default;
    };
    struct KeyHash {
        size_t operator()(const SampleKey& k) const noexcept {
            return std::hash<ULONGLONG>{}((ULONGLONG(k.pid) << 32) ^ k.created);
        }
    };
    std::unordered_map<SampleKey, ULONGLONG, KeyHash> prevCpu;
    ULONGLONG lastWall = 0;
    std::wstring ownDir;
    unsigned cores = 1;

    static ULONGLONG toU64(FILETIME ft) {
        return (ULONGLONG(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    static bool isVstmicProcess(const wchar_t* exeName) {
        return !_wcsicmp(exeName, L"VSTMic.exe") ||
               !_wcsicmp(exeName, L"VSTMic.UI.exe") ||
               !_wcsicmp(exeName, L"VSTMic.Engine.exe") ||
               !_wcsicmp(exeName, L"VSTMic.Plugin.exe");
    }

public:
    struct Snapshot {
        double cpuPercent = 0;
        double privateMiB = 0;
        double workingSetMiB = 0;
        unsigned processes = 0;
        unsigned workers = 0;
        bool hasCpu = false;
    };

    ProcessMetrics() : ownDir(vstmic::executableDir().wstring()) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        cores = std::max(1u, unsigned(si.dwNumberOfProcessors));
    }

    void reset() {
        prevCpu.clear();
        lastWall = 0;
    }

    Snapshot sample(ULONGLONG now = GetTickCount64()) {
        Snapshot result{};
        if (ownDir.empty()) return result;
        struct ScopedHandle {
            HANDLE h;
            ~ScopedHandle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
        };
        ScopedHandle snap{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
        if (snap.h == INVALID_HANDLE_VALUE) return result;

        std::unordered_map<SampleKey, ULONGLONG, KeyHash> nextCpu;
        double deltaCpu100ns = 0;
        const bool havePrev = lastWall != 0 && now > lastWall;
        const double wall100ns = havePrev ? double(now - lastWall) * 10000.0 : 0.0;

        PROCESSENTRY32W pe{sizeof(PROCESSENTRY32W)};
        for (BOOL ok = Process32FirstW(snap.h, &pe); ok; ok = Process32NextW(snap.h, &pe)) {
            if (!isVstmicProcess(pe.szExeFile)) continue;
            ScopedHandle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)};
            if (!proc.h) continue;

            wchar_t image[32768]{};
            DWORD len = 32768;
            if (!QueryFullProcessImageNameW(proc.h, 0, image, &len) || len == 0 || len >= 32768) continue;
            std::wstring_view pathView(image, len);
            auto slash = pathView.rfind(L'\\');
            if (slash == std::wstring_view::npos) continue;
            auto dir = pathView.substr(0, slash);
            if (dir.size() != ownDir.size() || _wcsnicmp(dir.data(), ownDir.c_str(), dir.size()) != 0) continue;

            ++result.processes;
            if (!_wcsicmp(pe.szExeFile, L"VSTMic.Plugin.exe")) ++result.workers;

            FILETIME c{}, e{}, k{}, u{};
            if (GetProcessTimes(proc.h, &c, &e, &k, &u)) {
                SampleKey key{pe.th32ProcessID, toU64(c)};
                ULONGLONG total = toU64(k) + toU64(u);
                nextCpu[key] = total;
                if (havePrev) {
                    auto it = prevCpu.find(key);
                    if (it != prevCpu.end() && total >= it->second) {
                        deltaCpu100ns += double(total - it->second);
                        result.hasCpu = true;
                    }
                }
            }

            PROCESS_MEMORY_COUNTERS_EX mem{};
            mem.cb = sizeof(mem);
            if (K32GetProcessMemoryInfo(proc.h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem), sizeof(mem))) {
                result.privateMiB += double(mem.PrivateUsage) / (1024.0 * 1024.0);
                result.workingSetMiB += double(mem.WorkingSetSize) / (1024.0 * 1024.0);
            }
        }

        if (result.hasCpu && wall100ns > 0)
            result.cpuPercent = std::clamp(100.0 * deltaCpu100ns / (wall100ns * cores), 0.0, 100.0);
        prevCpu = std::move(nextCpu);
        lastWall = now;
        return result;
    }

    static bool loadPreference() {
        DWORD value = 0, bytes = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, L"Software\\VSTMic", L"ShowMetrics",
                            RRF_RT_REG_DWORD, nullptr, &value, &bytes) == ERROR_SUCCESS && value != 0;
    }

    static void savePreference(bool show) {
        DWORD value = show ? 1u : 0u;
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\VSTMic", L"ShowMetrics",
                        REG_DWORD, &value, sizeof(value));
    }
};
}
