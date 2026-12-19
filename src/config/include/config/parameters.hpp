#pragma once
#include <string_view>

namespace vstmic {
struct Settings {
    double highPassHz = 80;
    double shelfHz = 7500;
    double shelfDb = -3;
    double thresholdDb = -18;
    double ratio = 3;
    double attackMs = 10;
    double releaseMs = 120;
    double makeupDb = 0;
};

struct Field {
    std::wstring_view kind;
    wchar_t const* key;
    wchar_t const* label;
    double low, high, step;
    double Settings::* value;
};
inline constexpr Field fields[]{
    {L"highpass", L"highPassHz", L"Cutoff (Hz)", 0, 500, 5, &Settings::highPassHz},
    {L"shelf", L"shelfHz", L"Shelf (Hz)", 1000, 20000, 250, &Settings::shelfHz},
    {L"shelf", L"shelfDb", L"Shelf gain (dB)", -18, 0, 1, &Settings::shelfDb},
    {L"compressor", L"thresholdDb", L"Threshold (dB)", -60, 0, 1, &Settings::thresholdDb},
    {L"compressor", L"ratio", L"Ratio", 1, 20, 0.5, &Settings::ratio},
    {L"compressor", L"makeupDb", L"Makeup (dB)", -24, 18, 1, &Settings::makeupDb},
    {L"compressor", L"attackMs", L"Attack (ms)", 0.1, 200, 1, &Settings::attackMs},
    {L"compressor", L"releaseMs", L"Release (ms)", 5, 2000, 5, &Settings::releaseMs},
};
}
