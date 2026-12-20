#pragma once
#include "dsp/meter.hpp"
#include "ipc/control.hpp"
#include "engine/factory.hpp"
#include "config/settings.hpp"
#include <chrono>
#include <variant>

namespace vstmic {
// Construct before streaming. Only the DSP thread processes stages.
// Keep each processor paired with its original slot even across disabled rows.
class SignalChain {
    using Plugin = std::unique_ptr<Effect>;
    struct Node {
        Processor processor;
        State::Meter* slot;
        PeakMeter peak{};
    };
    State& state;
    std::vector<Node> nodes;
    unsigned meterFrames = 0;

public:
    SignalChain(State& shared, const Session& settings, bool enabled) : state(shared) {
        for (auto& slot : state.stage) { slot.db = -96; slot.editor = 0; slot.fault = 0; }
        if (!enabled) return;
        nodes.reserve(settings.stages.size());
        for (size_t i = 0; i < settings.stages.size(); ++i) {
            const auto& stage = settings.stages[i];
            if (stage.enabled)
                nodes.push_back({createProcessor(stage), i < State::slots ? &state.stage[i] : nullptr});
        }
    }

    void waitForProbe() const {
        for (auto& node : nodes)
            if (auto plugin = std::get_if<Plugin>(&node.processor)) (*plugin)->waitUntilLoaded();
    }

    using Clock = std::chrono::steady_clock;
    // At 480 frames per packet, the 30 ms queue typically has 20 ms left
    // after render. Target 16 ms including dispatch and earlier stages.
    static DWORD remainingMs(Clock::time_point submitted, Clock::time_point now) {
        auto left = std::chrono::ceil<std::chrono::milliseconds>(submitted + std::chrono::milliseconds(16) - now);
        return left.count() > 0 ? DWORD(left.count()) : 0;
    }

    unsigned process(float* samples, unsigned frames, Clock::time_point submitted = Clock::now()) {
        if (state.mute) std::fill_n(samples, frames * 2, 0.f);
        LONG faults = 0, warning = 0;
        unsigned latency = 0;
        meterFrames += frames;
        const bool publish = meterFrames >= PeakMeter::interval;
        for (auto& node : nodes) {
            if (auto* filter = std::get_if<Biquad>(&node.processor)) filter->apply(samples, frames);
            else if (auto* comp = std::get_if<Compressor>(&node.processor)) comp->apply(samples, frames);
            else {
                auto& effect = std::get<Plugin>(node.processor);
                bool failed = !effect->process(samples, frames, remainingMs(submitted, Clock::now()));
                warning = std::max(warning, effect->stateWarning());
                latency += effect->latency();
                if (failed) ++faults;
                if (node.slot) {
                    node.slot->editor = effect->editor();
                    node.slot->fault = failed;
                    if (publish) {
                        auto& stats = state.plugins[node.slot - state.stage];
                        stats.processed = LONG(effect->processed);
                        stats.offline = LONG(effect->offline);
                        stats.noBudget = LONG(effect->noBudget);
                        stats.pending = LONG(effect->pendingReply);
                        stats.failures = LONG(effect->failedWorker);
                        stats.delay = LONG(effect->latency());
                        stats.measured = effect->hasMeasurement();
                        stats.present = 1;
                    }
                }
            }
            if (node.slot) {
                node.peak.observe(samples, frames);
                if (publish) node.slot->db = node.peak.readAndResetDb();
            }
        }
        state.faults = faults;
        state.stateWarning = warning;
        if (publish) meterFrames = 0;
        return latency;
    }

    bool report() const {
        bool ok = true;
        for (auto& node : nodes) {
            auto plugin = std::get_if<Plugin>(&node.processor);
            if (!plugin) continue;
            const auto& effect = **plugin;
            std::wcout << effect.label() << L" processed: " << effect.processed
                       << L", bypassed: " << effect.bypassed
                       << L", alignment frames: " << effect.latency()
                       << (effect.hasMeasurement() ? L" measured" : L" unconfirmed") << L'\n';
            if (effect.bypassed)
                std::wcout << L"  offline " << effect.offline << L", no budget " << effect.noBudget
                           << L", reply pending " << effect.pendingReply
                           << L", worker failure " << effect.failedWorker << L'\n';
            ok = ok && effect.processed && !effect.bypassed;
        }
        return ok;
    }
};
}
