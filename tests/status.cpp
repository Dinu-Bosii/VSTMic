#include "engine/control.hpp"
#include <string_view>

int main() {
    using namespace vstmic;
    State state{};
    auto matches = [&](Phase phase, std::wstring_view label, DWORD color) {
        state.phase = phase;
        auto status = audioStatus(state);
        return status.text == label && status.rgb == color;
    };
    constexpr DWORD red = 0xf57373, amber = 0xf6b15c, blue = 0x8dbbf7;
    if (!matches(Phase::starting, L"Checking audio devices", blue)) return 1;
    if (!matches(Phase::streaming, L"Starting audio", blue)) return 2;
    state.active = 1;
    if (!matches(Phase::streaming, L"Live", 0x77d59b)) return 3;
    state.faults = 1;
    if (!matches(Phase::streaming, L"Plugin unavailable · bypassed", amber)) return 4;
    state.bypass = 1;
    if (!matches(Phase::streaming, L"All effects bypassed", amber)) return 5;
    state.mute = 1;
    if (!matches(Phase::streaming, L"Microphone muted", amber)) return 6;
    if (!matches(Phase::restarting, L"Restarting audio", amber)) return 7;
    if (!matches(Phase::disconnectedInput, L"Input device disconnected", red)) return 8;
    if (!matches(Phase::disconnectedOutput, L"Output device disconnected", red)) return 9;
    if (!matches(Phase::disconnectedBoth, L"Input and output devices disconnected", red)) return 10;
    if (!matches(Phase::stalled, L"Audio engine unresponsive", red)) return 11;
}
