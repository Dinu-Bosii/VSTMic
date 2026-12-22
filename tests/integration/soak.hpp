#pragma once
#include "engine/transport.hpp"
#include "engine/chain.hpp"
#include "platform/windows/priority.hpp"
#include <chrono>
#include <iostream>
#include <fstream>

namespace vstmic {
// Fixed storage even for multi-day runs. Each bin rounds up to 0.1 ms.
struct PacketTimes {
    std::array<unsigned, 1002> bins{};
    unsigned count = 0;
    void record(double ms) {
        ++bins[ms > 100 ? 1001u : unsigned(std::ceil(ms * 10))];
        ++count;
    }
    void report(const wchar_t* name) const {
        if (!count) return;
        std::wcout << name << L" ms (p50/p95/p99/p99.9):";
        unsigned cumulative = 0, i = 0;
        for (unsigned rank : {500, 950, 990, 999}) {
            while (1000ull * cumulative < 1ull * count * rank)
                cumulative += bins[i++];
            if (i == bins.size()) std::wcout << L" >100";
            else std::wcout << L" " << (i - 1) / 10.;
        }
        std::wcout << L'\n';
    }
};

struct SoakPacer {
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    static constexpr auto period = std::chrono::milliseconds(10);

    TimePoint nextDue;
    unsigned lateInputs = 0;
    double maxInputLag = 0;

    explicit SoakPacer(TimePoint start) : nextDue(start) {}

    TimePoint due() const { return nextDue; }

    void recordWake(TimePoint wake) {
        auto late = wake - nextDue;
        double lag = std::chrono::duration<double, std::milli>(late).count();
        if (late > period) ++lateInputs;
        maxInputLag = std::max(maxInputLag, lag);
        nextDue = (late >= period ? wake : nextDue) + period;
    }
};

// Overnight and speech runs use private copies of saved plugin settings.
inline int soak(unsigned seconds, const char* speechPath, bool overnight) {
    using namespace std::chrono;
    using Clock = steady_clock;
    auto session = loadSettings();
    std::vector<float> speech;
    if (speechPath) {
        std::ifstream file(speechPath, std::ios::binary | std::ios::ate);
        auto bytes = std::streamoff(file.tellg());
        if (bytes <= 0 || bytes % sizeof(float) || bytes > 48000 * 60 * 4) return 64;
        speech.resize(size_t(bytes) / sizeof(float));
        if (!file.seekg(0).read(reinterpret_cast<char*>(speech.data()), bytes)) return 64;
        for (auto sample : speech) if (!std::isfinite(sample)) return 64;
    }
    if (speechPath || overnight) {
        for (auto& stage : session.stages)
            if (stage.enabled && stage.kind == L"vst3" && !std::filesystem::exists(
                settingsPath().parent_path() / "PluginState" / (stage.id + L".bin"))) return 65;
    } else for (auto& stage : session.stages) stage.id.clear();
    State state{};
    state.inputGain = LONG(std::lround(session.inputGain * 10));
    state.outputGain = LONG(std::lround(session.outputGain * 10));
    SignalChain chain(state, session, true);
    chain.waitForProbe();
    auto audio = std::make_unique<AudioTransport>(state);
    // File I/O stays off both time-critical threads. Read only shared counters.
    std::ofstream timeline;
    std::jthread monitor;
    if (overnight) {
        timeline.open("diagnostics.csv");
        if (!timeline) return 66;
        timeline << "elapsed_s,captured,returned,fallback_frames,expired_frames,queue_loss_frames,"
                    "underruns,drops,stage,processed,offline,no_budget,pending,worker_failures,delay_frames,measured,state_warning\n";
        monitor = std::jthread([&](std::stop_token stop) {
            auto start = Clock::now();
            do {
                std::this_thread::sleep_for(milliseconds(1000));
                auto elapsed = duration_cast<milliseconds>(Clock::now() - start).count();
                auto row = [&](size_t stage, const State::PluginStats& p) {
                    timeline << elapsed / 1000.0 << ',' << unsigned(state.captured) << ',' << unsigned(state.completed)
                             << ',' << unsigned(state.fallbackFrames) << ',' << unsigned(state.expired)
                             << ',' << unsigned(state.queueLost) << ',' << unsigned(state.underruns)
                             << ',' << unsigned(state.dropped) << ',' << stage << ',' << unsigned(p.processed)
                             << ',' << unsigned(p.offline) << ',' << unsigned(p.noBudget) << ',' << unsigned(p.pending)
                             << ',' << unsigned(p.failures) << ',' << unsigned(p.delay) << ',' << unsigned(p.measured)
                             << ',' << unsigned(state.stateWarning) << '\n';
                };
                bool any = false;
                for (size_t i = 0; i < State::slots; ++i) {
                    if (!state.plugins[i].present) continue;
                    row(i + 1, state.plugins[i]);
                    any = true;
                }
                if (!any) row(0, {});
                timeline.flush();
            } while (!stop.stop_requested() && timeline);
        });
    }
    Handle work(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Handle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE | SYNCHRONIZE));
    unsigned overBudget = 0, processed = 0, accepted = 0, slowDispatch = 0;
    double maxDispatch = 0, maxTotal = 0;
    PacketTimes processing, total;
    double maxMs = 0;
    std::jthread dsp([&](std::stop_token stop) {
        AudioPriority priority;
        while (!stop.stop_requested()) {
            bool busy = audio->processOne([&](auto& samples, unsigned n, auto queued) {
                auto before = Clock::now();
                double dispatch = duration<double, std::milli>(before - queued).count();
                maxDispatch = std::max(maxDispatch, dispatch);
                if (dispatch > 10) ++slowDispatch;
                auto delay = chain.process(samples.data(), n, queued);
                double ms = duration<double, std::milli>(Clock::now()-before).count();
                processing.record(ms);
                total.record(dispatch + ms);
                maxTotal = std::max(maxTotal, dispatch + ms);
                maxMs = std::max(maxMs, ms);
                if (ms > 10) ++overBudget;
                ++processed;
                return delay;
            });
            if (!busy) WaitForSingleObject(work.value, 50);
        }
    });
    unsigned seed = 42;
    size_t invalid = 0;
    AudioPriority ioPriority;
    SoakPacer pacer(Clock::now());
    const unsigned blocks = seconds * 100;
    for (unsigned index = 0; index < blocks; ++index) {
        auto due = pacer.due();
        auto now = Clock::now();
        auto ticks = duration_cast<nanoseconds>(due - now).count() / 100;
        if (ticks > 0) {
            LARGE_INTEGER interval{};
            interval.QuadPart = -ticks;
            if (!SetWaitableTimer(timer.value, &interval, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(timer.value, 5000) != WAIT_OBJECT_0) return 3;
            now = Clock::now();
        }
        pacer.recordWake(now);
        audio->drain();
        float samples[960];
        for (unsigned i = 0; i < 480; ++i) {
            if (!speech.empty()) {
                samples[2*i] = samples[2*i+1] = speech[(480ull * index + i) % speech.size()];
                continue;
            }
            seed = seed * 1664525u + 1013904223u;
            double t = (index % 100 * 480 + i) / 48000.;
            samples[2*i] = samples[2*i+1] = float(0.1 * std::sin(2 * std::numbers::pi * 180 * t)
                + 0.04 * (double(seed >> 8)/16777216. - 0.5));
        }
        audio->submit(samples, 480, [&]{ ++accepted; SetEvent(work.value); });
        auto out = audio->render(480);
        for (int i = 0; i < 960; ++i) if (!std::isfinite(out[i])) ++invalid;
    }
    // Drain in-flight work without extending the playback measurement.
    for (int i = 0; i < 500 && unsigned(state.completed) != accepted; ++i) {
        audio->drain();
        Sleep(1);
    }
    dsp.request_stop();
    SetEvent(work.value);
    dsp.join();
    audio->drain();
    if (overnight) {
        monitor.request_stop();
        monitor.join();
        if (!timeline) return 66;
    }
    auto stats = audio->stats();
    std::wcout << L"Packets " << processed << L"/" << blocks << L", DSP >10ms " << overBudget
               << L", max ms " << maxMs << L", fallback frames " << stats.fallback
               << L", expired " << stats.expired << L", queue loss " << stats.lost
               << L", underruns " << stats.underruns << L", drops " << stats.drops
               << L", nonfinite samples " << invalid << L'\n';
    std::wcout << L"Input wakeups >10ms late " << pacer.lateInputs << L", max ms " << pacer.maxInputLag
               << L", DSP queue waits >10ms " << slowDispatch << L", max ms " << maxDispatch
               << L", max submit-to-processed ms " << maxTotal << L'\n';
    processing.report(L"DSP");
    total.report(L"Submit to processed");
    bool plugins = chain.report();
    if (((speechPath || overnight) && state.stateWarning) || (speechPath && !stats.outputPeak)) return 65;
    return plugins && processed == blocks && !invalid && !stats.expired && !stats.fallback &&
        !stats.lost && !stats.underruns && !stats.drops ? 0 : 2;
}
}
