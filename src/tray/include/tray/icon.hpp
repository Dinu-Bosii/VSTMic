#pragma once
#include <windows.h>

namespace vstmic {
inline HICON chainIcon(DWORD rgb) {
    constexpr int size = 32;
    auto source = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101),
                                                IMAGE_ICON, size, size, LR_SHARED));
    if (!source) return nullptr;
    BITMAPINFO info{};
    auto& h = info.bmiHeader;
    h.biSize = sizeof(h);
    h.biWidth = size;
    h.biHeight = -size;
    h.biPlanes = 1;
    h.biBitCount = 32;
    ICONINFO icon{};
    if (!GetIconInfo(source, &icon)) return CopyIcon(source);
    auto dc = CreateCompatibleDC(nullptr);
    DWORD pixels[size * size]{};
    HICON result = nullptr;
    if (dc && icon.hbmColor &&
        GetDIBits(dc, icon.hbmColor, 0, size, pixels, &info, DIB_RGB_COLORS) == size) {
        for (auto& pixel : pixels) {
            DWORD alpha = pixel >> 24;
            auto scale = [=](DWORD value) { return (value & 255) * alpha / 255; };
            pixel = (alpha << 24) | (scale(rgb >> 16) << 16) | (scale(rgb >> 8) << 8) | scale(rgb);
        }
        if (SetDIBits(dc, icon.hbmColor, 0, size, pixels, &info, DIB_RGB_COLORS) == size)
            result = CreateIconIndirect(&icon);
    }
    if (dc) DeleteDC(dc);
    DeleteObject(icon.hbmMask);
    DeleteObject(icon.hbmColor);
    if (!result) return CopyIcon(source);
    return result;
}
}
