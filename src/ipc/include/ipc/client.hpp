#pragma once
#include "ipc/control.hpp"
#include "ipc/messages.hpp"
#include <cmath>
#include <memory>

namespace vstmic {
// UI-side view of the protocol. An unconnected client supports offline UI tests.
class EngineClient {
    std::unique_ptr<Control> mapping;
    State offline{};
    State& state() { return mapping ? *mapping->state : offline; }
public:
    static constexpr auto slots = State::slots;
    void connect(const wchar_t* name) { mapping = std::make_unique<Control>(name, false); }
    bool active() { return state().active != 0; }
    bool preview() { return state().phase == Phase::preview; }
    bool starting() {
        Phase p = state().phase;
        return p == Phase::starting || p == Phase::loading || p == Phase::restarting || p == Phase::streaming;
    }
    bool muted() { return state().mute != 0; }
    bool bypassed() { return state().bypass != 0; }
    void toggleMute() { state().mute.toggle(); }
    void toggleBypass() { state().bypass.toggle(); }
    Status status() { return audioStatus(state()); }
    LONG inputDb() { return active() ? LONG(state().inputDb) : -96; }
    LONG outputDb() { return active() && !muted() && !state().test ? LONG(state().outputDb) : -96; }

    enum class Gain { input, output };
    double gain(Gain side, double saved) {
        if (!mapping || state().test) return saved;
        return (side == Gain::input ? state().inputGain : state().outputGain) / 10.;
    }
    void setGain(Gain side, double db) {
        if (!mapping || state().test) return;
        auto& value = side == Gain::input ? state().inputGain : state().outputGain;
        value = LONG(std::lround(db * 10));
    }

    LONG deviceRevision() { return state().devicesChanged; }
    LONG generation() { return state().engineGeneration; }
    bool adjust(size_t index, const Settings& settings, LONG engine) {
        if (index >= slots || !active() || state().test || generation() != engine) return false;
        state().params[index].publish(settings, engine);
        return generation() == engine && active();
    }
    bool setStageEnabled(size_t index, bool enabled, LONG engine) {
        if (index >= slots || !active() || state().test || generation() != engine) return false;
        state().stage[index].enabled = enabled ? 1 : 0;
        return generation() == engine && active();
    }

    struct Latency {
        unsigned pluginFrames = 0;
        unsigned pluginCount = 0;
        bool allMeasured = true;
    };
    Latency latencyInfo() {
        Latency info{};
        if (!active()) return info;
        LONG gen = generation();
        for (size_t i = 0; i < slots; ++i) {
            const auto& p = state().plugins[i];
            if (!p.present) continue;
            ++info.pluginCount;
            info.pluginFrames += unsigned(std::max<LONG>(0, LONG(p.delay)));
            if (!p.measured) info.allMeasured = false;
        }
        return (active() && generation() == gen) ? info : Latency{};
    }

    struct Level { LONG db; bool fault; bool editor; bool loading = false; };
    Level level(size_t index) {
        if (index >= slots || !active()) return {-96, false, false, false};
        auto& slot = state().stage[index];
        LONG fault = slot.fault;
        return {slot.db, fault == 1, bool(slot.editor), fault == 2};
    }
    void openEditor(size_t index) {
        if (index >= slots || !active()) return;
        auto hwnd = static_cast<HWND>(LongToHandle(state().stage[index].editor));
        DWORD pid = 0;
        if (GetWindowThreadProcessId(hwnd, &pid)) {
            AllowSetForegroundWindow(pid);
            PostMessageW(hwnd, ipc::openEditorMessage, 0, 0);
        }
    }
    void discardEditorState(size_t index) {
        if (index >= slots || !active()) return;
        auto hwnd = static_cast<HWND>(LongToHandle(state().stage[index].editor));
        if (!hwnd) return;
        DWORD_PTR reply{};
        SendMessageTimeoutW(hwnd, ipc::discardEditorStateMessage, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 300, &reply);
    }
};
}
