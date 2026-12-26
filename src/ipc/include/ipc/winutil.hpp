#pragma once
#include <windows.h>
#include <objbase.h>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace vstmic {
inline std::wstring executablePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD len = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
        if (len == 0) return {};
        if (len < buf.size()) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) return {};
        buf.resize(buf.size() * 2);
    }
}

inline std::filesystem::path executableDir() {
    auto path = executablePath();
    return path.empty() ? std::filesystem::path{} : std::filesystem::path(path).parent_path();
}

inline std::wstring newGuidString() {
    GUID id{};
    wchar_t text[40]{};
    if (FAILED(CoCreateGuid(&id)) || StringFromGUID2(id, text, 40) < 39)
        throw std::runtime_error("GUID generation failed");
    return std::wstring(text + 1, 36);
}
}
