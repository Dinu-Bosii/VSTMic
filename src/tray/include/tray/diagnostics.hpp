#pragma once
#include "ipc/control.hpp"
#include <string>
#include <vector>

namespace vstmic {
// Only the supervisor formats snapshots. Never include paths, endpoint names or audio.
struct Diagnostics {
    std::vector<std::wstring> metrics;
    std::vector<std::vector<std::wstring>> plugins;

    explicit Diagnostics(const State& state) {
        auto number = [](LONG value) { return std::to_wstring(static_cast<DWORD>(value)); };
        metrics = {
            L"Captured blocks    " + number(state.captured),
            L"Returned DSP blocks    " + number(state.completed),
            L"Queue rejected frames    " + number(state.queueLost),
            L"Late DSP frames    " + number(state.expired),
            L"Dry fallback frames    " + number(state.fallbackFrames),
            L"Buffer overflow frames    " + number(state.dropped),
            L"Output underruns    " + number(state.underruns),
            L"Unavailable plugins    " + number(state.faults)
        };
        for (size_t i = 0; i < State::slots; ++i) {
            const auto& p = state.plugins[i];
            if (!p.present) continue;
            plugins.push_back({L"Stage " + std::to_wstring(i + 1) +
                (state.stage[i].fault ? L" (bypassed)" : L"") +
                L"    " + number(p.delay) + L" frames" +
                (p.measured ? L" measured" : L" unconfirmed"),
                L"Processed blocks    " + number(p.processed),
                L"Offline    " + number(p.offline),
                L"No DSP budget    " + number(p.noBudget),
                L"Reply pending    " + number(p.pending),
                L"Worker failure    " + number(p.failures)});
        }
    }

    std::wstring text() const {
        std::wstring result;
        for (auto& row : metrics) result += row + L"\r\n";
        for (auto& plugin : plugins) {
            result += L"\r\n";
            for (auto& row : plugin) result += row + L"\r\n";
        }
        return result;
    }
};
}
