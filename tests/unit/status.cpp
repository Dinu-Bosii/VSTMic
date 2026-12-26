#include "ipc/control.hpp"
#include "tray/retry.hpp"
#include "tray/alerts.hpp"
#include "tray/diagnostics.hpp"
#include <string_view>

// Use the actual named mapping in two processes, with independent writers.
static void exercise(vstmic::State& state) {
    for (int i = 0; i < 100001; ++i) {
        state.captured.increment();
        state.mute.toggle();
        state.bypass.toggle();
    }
}

int wmain(int argc, wchar_t** argv) {
    using namespace vstmic;
    State sample{};
    auto& plugin = sample.plugins[2];
    plugin.present = 1;
    plugin.delay = 2400;
    plugin.noBudget = 7;
    plugin.pending = 4;
    sample.queueLost = 480;
    sample.stage[2].fault = 1;
    auto report = Diagnostics(sample).text();
    for (auto pos = report.find(L"  "); pos != std::wstring::npos; pos = report.find(L"  "))
        report.erase(pos, 1);
    if (report.find(L"Stage 3 (bypassed) 2400 frames unconfirmed") == std::wstring::npos ||
        report.find(L"No DSP budget 7") == std::wstring::npos || report.find(L"Reply pending 4") == std::wstring::npos ||
        report.find(L"Queue rejected frames 480") == std::wstring::npos) return 40;
    sample.resetDiagnostics();
    if (!Diagnostics(sample).plugins.empty() || sample.queueLost || sample.stage[2].fault) return 41;
    if (argc == 2) {
        Control peer(argv[1], false);
        peer.state->active = 1;
        auto start = GetTickCount64();
        while (!peer.state->test) {
            if (GetTickCount64() - start > 3000) return 28;
            Sleep(1);
        }
        exercise(*peer.state);
        return 0;
    }
    auto name = L"Local\\VSTMic.StatusTest." + std::to_wstring(GetCurrentProcessId());
    Control mapping(name.c_str(), true);
    auto command = L"\"" + std::wstring(argv[0]) + L"\" " + name;
    PROCESS_INFORMATION process{};
    STARTUPINFOW startup{sizeof(STARTUPINFOW)};
    if (!CreateProcessW(argv[0], command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &process)) return 25;
    Handle child(process.hProcess), thread(process.hThread);
    auto start = GetTickCount64();
    while (!mapping.state->active) {
        if (GetTickCount64() - start > 3000) return 29;
        Sleep(1);
    }
    mapping.state->test = 1;
    exercise(*mapping.state);
    DWORD code;
    if (WaitForSingleObject(child.value, 5000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.value, &code) || code) return 26;
    if (mapping.state->captured != 200002 || mapping.state->mute || mapping.state->bypass) return 27;
    EngineRetry retry;
    uint64_t now = 100;
    for (unsigned delay : {1500u, 3000u, 6000u, 12000u, 30000u, 60000u, 60000u, 60000u}) {
        retry.schedule(now);
        if (!retry.pending() || retry.due(now+delay-1) || !retry.due(now+delay)) return 18;
        now += delay;
        retry.attempted();
        if (retry.pending()) return 19;
    }
    retry.progress(now);
    retry.interrupted();
    retry.progress(now+20000);
    retry.progress(now+80000);
    retry.schedule(now+80000);
    if (!retry.due(now+81500)) return 20;
    retry.reset();
    if (retry.pending()) return 21;
    State state{};
    auto matches = [&](Phase phase, std::wstring_view label, DWORD color) {
        state.phase = phase;
        auto status = audioStatus(state);
        return status.text == label && status.rgb == color;
    };
    constexpr DWORD red = 0xf57373, amber = 0xf6b15c, blue = 0x8dbbf7;
    Progress monitor{};
    if (monitor.sample(state) != Phase::captureStalled) return 12;
    state.captured = 1;
    if (monitor.sample(state) != Phase::dryFallback) return 13;
    state.captured = 2;
    state.completed = 1;
    if (monitor.sample(state) != Phase::streaming) return 14;
    state.captured = 3;
    state.completed = 2;
    state.fallbackFrames = 480;
    if (monitor.sample(state) != Phase::dryFallback) return 15;
    for (int i = 0; i < 3; ++i) {
        state.heartbeat = i+1;
        if (monitor.sample(state) != Phase::captureStalled) return 16;
    }
    if (monitor.silentTicks != 3) return 17;
    if (!matches(Phase::setup, L"Select input and output devices", blue)) return 25;
    if (!matches(Phase::starting, L"Checking audio devices", blue)) return 1;
    if (!matches(Phase::streaming, L"Starting audio", blue)) return 2;
    state.active = 1;
    if (!matches(Phase::streaming, L"Live", 0x77d59b)) return 3;
    state.stateWarning = 1;
    if (!matches(Phase::streaming, L"Plugin settings restored from backup", amber)) return 22;
    state.stateWarning = 2;
    if (!matches(Phase::streaming, L"Could not save plugin settings", red)) return 23;
    state.stateWarning = 3;
    if (!matches(Phase::streaming, L"Could not restore plugin settings", red)) return 24;
    state.stateWarning = 0;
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
    if (!matches(Phase::captureStalled, L"Input stream stalled", red) ||
        !matches(Phase::dryFallback, L"Processing delayed · check audio", amber)) return 42;
    if (!matches(Phase::stalled, L"Audio engine unresponsive", red)) return 11;
    DeviceAlert alert;
    for (Phase p : {Phase::starting, Phase::preview, Phase::test, Phase::deviceError})
        if (alert.update(p) != nullptr) return 43;
    auto inMsg = alert.update(Phase::disconnectedInput);
    if (!inMsg || std::wstring_view(inMsg).find(L"Input") == std::wstring_view::npos) return 44;
    if (alert.update(Phase::disconnectedInput) != nullptr) return 45;
    if (alert.update(Phase::disconnectedBoth) == nullptr) return 46;
    if (alert.update(Phase::streaming) != nullptr) return 47;
    auto outMsg = alert.update(Phase::disconnectedOutput);
    if (!outMsg || std::wstring_view(outMsg).find(L"Output") == std::wstring_view::npos) return 48;
    if (alert.update(Phase::loading) != nullptr) return 49;
    if (alert.update(Phase::disconnectedOutput) == nullptr) return 50;
}
