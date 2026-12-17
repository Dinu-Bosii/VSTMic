#pragma once
#include "audio/meter.hpp"
#include "engine/control.hpp"
#include "engine/effect.hpp"
#include "engine/settings.hpp"
#include <chrono>
#include <variant>

namespace vstmic {
// Construct before streaming. Only the DSP thread processes stages.
// Keep each processor paired with its original slot even across disabled rows.
class SignalChain {
    using Plugin = std::unique_ptr<Effect>;
    using Processor = std::variant<Biquad, Compressor, Plugin>;
    struct Node {
        Processor processor;
        State::Meter* slot;
        PeakMeter peak{};
    };
    State& state;
    std::vector<Node> nodes;
    unsigned meterFrames = 0;

    static Processor create(const Stage& stage) {
        auto& p = stage.params;
        if (stage.kind == L"highpass") return Biquad::highPass(p.highPassHz);
        if (stage.kind == L"shelf") return Biquad::highShelf(p.shelfHz, p.shelfDb);
        if (stage.kind == L"compressor") return Compressor(p);
        return std::make_unique<Effect>(stage.path, L"VSTMic.Plugin.exe", stage.id);
    }

public:
    SignalChain(State& shared, const Session& settings, bool enabled) : state(shared) {
        for (auto& slot : state.stage) { slot.db = -96; slot.editor = 0; slot.fault = 0; }
        if (!enabled) return;
        nodes.reserve(settings.stages.size());
        for (size_t i = 0; i < settings.stages.size(); ++i) {
            const auto& stage = settings.stages[i];
            if (stage.enabled)
                nodes.push_back({create(stage), i < State::slots ? &state.stage[i] : nullptr});
        }
    }

    void waitForProbe() const {
        for (auto& node : nodes)
            if (auto plugin = std::get_if<Plugin>(&node.processor)) (*plugin)->waitUntilLoaded();
    }

    unsigned process(float* samples, unsigned frames) {
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::milliseconds(10);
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
                auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
                bool failed = !effect->process(samples, frames, left.count() > 0 ? DWORD(left.count()) : 0);
                warning = std::max(warning, effect->stateWarning());
                latency += effect->latency();
                if (failed) ++faults;
                if (node.slot) {
                    node.slot->editor = effect->editor();
                    node.slot->fault = failed;
                }
            }
            if (node.slot) {
                node.peak.observe(samples, frames);
                if (publish) node.slot->db = node.peak.readAndResetDb();
            }
        }
        state.faults = faults;
        InterlockedExchange(&state.stateWarning, warning);
        return latency;
        if (publish) meterFrames = 0;
    }

    bool report() const {
        bool ok = true;
        for (auto& node : nodes) {
            auto plugin = std::get_if<Plugin>(&node.processor);
            if (!plugin) continue;
            const auto& effect = **plugin;
            std::wcout << effect.label() << L" processed: " << effect.processed
                       << L", bypassed: " << effect.bypassed << L'\n';
            ok = ok && effect.processed && !effect.bypassed;
        }
        return ok;
    }
};
}
