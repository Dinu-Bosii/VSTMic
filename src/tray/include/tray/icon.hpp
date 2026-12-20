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
    void* bits = nullptr;
    auto color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color) return nullptr;
    auto dc = CreateCompatibleDC(nullptr);
    auto previous = dc ? SelectObject(dc, color) : nullptr;
    bool drawn = previous && DrawIconEx(dc, 0, 0, source, size, size, 0, nullptr, DI_NORMAL);
    if (previous) SelectObject(dc, previous);
    if (dc) DeleteDC(dc);
    if (!drawn) {
        DeleteObject(color);
        return nullptr;
    }
    GdiFlush();
    auto pixels = static_cast<DWORD*>(bits);
    for (int i = 0; i < size * size; ++i) {
        DWORD alpha = pixels[i] >> 24;
        auto scale = [=](DWORD value) { return (value & 255) * alpha / 255; };
        pixels[i] = (alpha << 24) | (scale(rgb >> 16) << 16) | (scale(rgb >> 8) << 8) | scale(rgb);
    }
    BYTE maskBits[size * size / 8]{};
    auto mask = CreateBitmap(size, size, 1, 1, maskBits);
    ICONINFO icon{TRUE, 0, 0, mask, color};
    auto result = CreateIconIndirect(&icon);
    DeleteObject(mask);
    DeleteObject(color);
    return result;
}
}
