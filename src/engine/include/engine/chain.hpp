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
        bool shelf;
        bool enabled;
        LONG seen = 0;
        PeakMeter peak{};
    };
    State& state;
    std::vector<Node> nodes;
    const LONG generation;
    unsigned meterFrames = 0;
    std::array<float, 2 * Block::limit> previous{};

    template<class T>
    void applyBuiltin(Node& node, T& current, float* samples, unsigned frames) {
        Settings params;
        if (!node.slot || frames > Block::limit ||
            !state.params[node.slot - state.stage].read(node.seen, params, generation)) {
            current.apply(samples, frames);
            return;
        }
        // Crossfade one packet. Only the edited stage runs twice.
        std::copy_n(samples, 2 * frames, previous.data());
        auto old = current;
        old.apply(previous.data(), frames);
        if constexpr (std::is_same_v<T, Biquad>) {
            current = node.shelf ? Biquad::highShelf(params.shelfHz, params.shelfDb)
                                 : Biquad::highPass(params.highPassHz);
        } else {
            auto next = Compressor(params);
            next.inheritEnvelope(current);
            current = next;
        }
        current.apply(samples, frames);
        for (unsigned i = 0; i < 2 * frames; ++i)
            samples[i] = std::lerp(previous[i], samples[i], float(i / 2 + 1) / frames);
    }

    template<class T>
    void processBuiltin(Node& node, T& current, float* samples, unsigned frames, bool stageEnabled, bool publish) {
        if (!stageEnabled && !node.enabled) {
            if (node.slot && publish) { node.peak.readAndResetDb(); node.slot->db = -96; }
            return;
        }
        if (stageEnabled != node.enabled) {
            if (stageEnabled) {
                Settings params;
                if (node.slot && state.params[node.slot - state.stage].read(node.seen, params, generation)) {
                    if constexpr (std::is_same_v<T, Biquad>) {
                        current = node.shelf ? Biquad::highShelf(params.shelfHz, params.shelfDb)
                                             : Biquad::highPass(params.highPassHz);
                    } else {
                        current = Compressor(params);
                    }
                } else {
                    current.reset();
                }
            }
            if (frames <= Block::limit) {
                std::copy_n(samples, 2 * frames, previous.data());
                if (stageEnabled) current.apply(samples, frames);
                else current.apply(previous.data(), frames);
                for (unsigned i = 0; i < 2 * frames; ++i)
                    samples[i] = std::lerp(previous[i], samples[i], float(i / 2 + 1) / frames);
            }
            node.enabled = stageEnabled;
        } else {
            applyBuiltin(node, current, samples, frames);
        }
        if (node.slot) {
            if (stageEnabled) node.peak.observe(samples, frames);
            if (publish) node.slot->db = stageEnabled ? node.peak.readAndResetDb() : (node.peak.readAndResetDb(), -96L);
        }
    }

public:
    SignalChain(State& shared, const Session& settings, bool enabled) : state(shared), generation(shared.engineGeneration) {
        for (auto& slot : state.stage) { slot.db = -96; slot.editor = 0; slot.fault = 0; slot.enabled = 0; }
        if (!enabled) return;
        nodes.reserve(settings.stages.size());
        for (size_t i = 0; i < settings.stages.size(); ++i) {
            const auto& stage = settings.stages[i];
            if (i < State::slots) {
                state.stage[i].enabled = stage.enabled ? 1 : 0;
                if (stage.enabled && stage.kind == L"vst3") state.stage[i].fault = 2;
            }
            nodes.push_back({createProcessor(stage), i < State::slots ? &state.stage[i] : nullptr,
                             stage.kind == L"shelf", stage.enabled});
        }
    }

    void waitForProbe() const {
        for (auto& node : nodes)
            if (node.enabled)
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
            const bool stageEnabled = node.slot ? (LONG(node.slot->enabled) != 0) : node.enabled;
            if (auto* filter = std::get_if<Biquad>(&node.processor)) {
                processBuiltin(node, *filter, samples, frames, stageEnabled, publish);
            } else if (auto* comp = std::get_if<Compressor>(&node.processor)) {
                processBuiltin(node, *comp, samples, frames, stageEnabled, publish);
            } else {
                auto& effect = std::get<Plugin>(node.processor);
                bool ok = effect->process(samples, frames, remainingMs(submitted, Clock::now()), stageEnabled);
                node.enabled = stageEnabled;
                if (!stageEnabled) {
                    if (node.slot) {
                        node.slot->editor = effect->editor();
                        node.slot->fault = 0;
                        if (publish) { node.peak.readAndResetDb(); node.slot->db = -96; }
                    }
                    continue;
                }
                bool failed = !ok;
                bool loading = failed && effect->loading();
                warning = std::max(warning, effect->stateWarning());
                latency += effect->latency();
                if (failed && !loading) ++faults;
                if (node.slot) {
                    node.slot->editor = effect->editor();
                    node.slot->fault = loading ? 2 : failed ? 1 : 0;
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
                    node.peak.observe(samples, frames);
                    if (publish) node.slot->db = node.peak.readAndResetDb();
                }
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
            if (!node.enabled) continue;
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
