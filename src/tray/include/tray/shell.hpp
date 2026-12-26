#pragma once
#include <windows.h>
#include <shellapi.h>
#include <string>

namespace vstmic {
inline constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

inline bool copyText(HWND owner, const std::wstring& text) {
    auto bytes = (text.size() + 1) * sizeof(wchar_t);
    auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    auto data = GlobalLock(memory);
    if (data) {
        memcpy(data, text.c_str(), bytes);
        GlobalUnlock(memory);
        if (OpenClipboard(owner)) {
            bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) return true;
        }
    }
    GlobalFree(memory);
    return false;
}

inline void showNotification(const NOTIFYICONDATAW& baseIcon, const wchar_t* title,
                             const wchar_t* message, DWORD infoFlags = NIIF_WARNING) {
    auto note = baseIcon;
    note.uFlags = NIF_INFO;
    note.dwInfoFlags = infoFlags;
    wcsncpy_s(note.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(note.szInfo, message, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &note);
}

inline std::wstring startupCommand() {
    wchar_t path[260]{};
    auto length = GetModuleFileNameW(nullptr, path, 260);
    if (!length || length >= 260) return {};
    auto command = L"\"" + std::wstring(path) + L"\" --background";
    return command.size() < 260 ? command : std::wstring{};
}

inline LONG readStartup(std::wstring& value) {
    wchar_t data[261]{};
    DWORD bytes = sizeof(data);
    auto result = RegGetValueW(HKEY_CURRENT_USER, runKey, L"VSTMic", RRF_RT_REG_SZ,
                               nullptr, data, &bytes);
    if (result == ERROR_SUCCESS) value = data;
    return result;
}
}
