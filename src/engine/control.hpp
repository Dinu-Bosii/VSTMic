#pragma once
#include "plugin/channel.hpp"

namespace vstmic {
enum class Phase : LONG {
    starting, loading, restarting, streaming, disconnectedInput, disconnectedOutput,
    disconnectedBoth, invalidSettings, duplicate, stopped, stalled, preview, test, captureStalled, dryFallback, deviceError
};

struct State {
    volatile LONG mute, bypass, stop, active, faults, heartbeat, test;
    volatile LONG inputDb, outputDb;
    volatile LONG inputGain, outputGain; // Tenths of a dB
    static constexpr size_t slots = 256;
    struct Meter { volatile LONG db, editor, fault; } stage[slots];
    volatile Phase phase;
    volatile LONG captured, completed, fallbackFrames, underruns, stateWarning;
};

// Sample once per supervisor tick. Packet progress is independent of audio level.
struct Progress {
    LONG captured{}, completed{}, fallback{}, underruns{};
    unsigned silentTicks{};
    Phase sample(State& state) {
        auto read = [](volatile LONG& counter) { return InterlockedCompareExchange(&counter, 0, 0); };
        LONG input = read(state.captured), dsp = read(state.completed);
        LONG dry = read(state.fallbackFrames), gaps = read(state.underruns);
        silentTicks = input == captured ? silentTicks + 1 : 0;
        bool late = dsp == completed || dry != fallback || gaps != underruns;
        captured = input;
        completed = dsp;
        fallback = dry;
        underruns = gaps;
        if (silentTicks) return Phase::captureStalled;
        return late && !state.bypass && !state.mute ? Phase::dryFallback : Phase::streaming;
    }
};

struct Status {
    const wchar_t* text;
    DWORD rgb;
};

// The tray owns lifecycle transitions. Both views resolve live controls in the same order.
inline Status audioStatus(const State& state) {
    constexpr DWORD error = 0xf57373, pending = 0xf6b15c, info = 0x8dbbf7;
    switch (state.phase) {
    case Phase::starting: return {L"Checking audio devices", info};
    case Phase::loading: return {L"Loading audio effects", info};
    case Phase::restarting: return {L"Restarting audio", pending};
    case Phase::disconnectedInput: return {L"Input device disconnected", error};
    case Phase::disconnectedOutput: return {L"Output device disconnected", error};
    case Phase::disconnectedBoth: return {L"Input and output devices disconnected", error};
    case Phase::invalidSettings: return {L"Invalid settings. Check VSTMic.json", error};
    case Phase::duplicate: return {L"Another audio engine is running", error};
    case Phase::stopped: return {L"Audio stopped. Restart from the tray", error};
    case Phase::stalled: return {L"Audio engine unresponsive", error};
    case Phase::captureStalled: return {L"Input stream stalled", error};
    case Phase::dryFallback: return {L"Processing delayed · check audio", pending};
    case Phase::deviceError: return {L"Audio devices unavailable · retrying", error};
    case Phase::preview: return {L"Preview · audio off", info};
    case Phase::test: return {L"Silent audio test", info};
    case Phase::streaming: break;
    }
    if (!state.active) return {L"Starting audio", info};
    if (state.mute) return {L"Microphone muted", pending};
    if (state.bypass) return {L"All effects bypassed", pending};
    if (state.faults) return {L"Plugin unavailable · bypassed", pending};
    switch (state.stateWarning) {
    case 1: return {L"Plugin settings restored from backup", pending};
    case 2: return {L"Could not save plugin settings", error};
    case 3: return {L"Could not restore plugin settings", error};
    }
    return {L"Live", 0x77d59b};
}

struct Control {
    Handle mapping;
    State* state;
    Control(const wchar_t* name, bool owner)
        : mapping(owner ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                            0, sizeof(State), name)
                        : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name)),
          state(static_cast<State*>(MapViewOfFile(mapping.value, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(State)))) {
        if (!state) throw std::runtime_error("Cannot map engine controls");
    }
    ~Control() { UnmapViewOfFile(state); }
};
}
