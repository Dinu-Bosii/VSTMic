#pragma once
#include <windows.h>
#include <cmath>

namespace vstmic {
// Four samples per axis keep the small microphone silhouette legible at tray sizes.
inline HICON microphoneIcon(DWORD rgb) {
    constexpr int size = 32;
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
    for (int i = 0; i < size * size; ++i) {
        int count = 0;
        for (int j = 0; j < 16; ++j) {
            double x = i % size + (j % 4 + 0.5)/4 - 16;
            double y = i / size + (j / 4 + 0.5)/4;
            double d = std::hypot(x, y - 14);
            if (std::hypot(x, std::max(0., std::abs(y - 10) - 4)) < 5 ||
                (y >= 14 && d > 7 && d < 10) ||
                (y >= 12 && y < 14 && std::abs(x) > 7 && std::abs(x) < 10) ||
                (y >= 23 && y <= 30 && std::abs(x) < 1.5) ||
                (y >= 27 && y <= 30 && std::abs(x) < 6)) ++count;
        }
        auto scale = [=](DWORD value) { return (value & 255) * count / 16; };
        static_cast<DWORD*>(bits)[i] = (scale(255) << 24) | (scale(rgb >> 16) << 16) |
                                       (scale(rgb >> 8) << 8) | scale(rgb);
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
