#pragma once
#include "engine/transport.hpp"
#include "engine/chain.hpp"
#include "platform/windows/priority.hpp"
#include <chrono>
#include <iostream>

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

// Opt-in pacing harness. Never open devices or access per-instance snapshots.
inline int soak(unsigned seconds) {
    using namespace std::chrono;
    using Clock = steady_clock;
    auto session = loadSettings();
    for (auto& stage : session.stages) stage.id.clear();
    State state{};
    SignalChain chain(state, session, true);
    chain.waitForProbe();
    auto audio = std::make_unique<AudioTransport>(state);
    Handle work(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Handle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE | SYNCHRONIZE));
    // Each timestamp is published before its corresponding queue entry.
    // The test has one producer and one consumer, with at most eight in flight.
    std::array<Clock::time_point, 16> submitted{};
    unsigned overBudget = 0, processed = 0, accepted = 0, lateInputs = 0, slowDispatch = 0;
    double maxInputLag = 0, maxDispatch = 0, maxTotal = 0;
    PacketTimes processing, total;
    double maxMs = 0;
    std::jthread dsp([&](std::stop_token stop) {
        AudioPriority priority;
        while (!stop.stop_requested()) {
            bool busy = audio->processOne([&](auto& samples, unsigned n) {
                auto before = Clock::now();
                const auto queued = submitted[processed % submitted.size()];
                double dispatch = duration<double, std::milli>(before - queued).count();
                maxDispatch = std::max(maxDispatch, dispatch);
                if (dispatch > 10) ++slowDispatch;
                auto delay = chain.process(samples.data(), n);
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
    const auto origin = Clock::now();
    const unsigned blocks = seconds * 100;
    for (unsigned index = 0; index < blocks; ++index) {
        auto due = origin + milliseconds(10ull * index);
        auto ticks = duration_cast<nanoseconds>(due - Clock::now()).count() / 100;
        if (ticks > 0) {
            LARGE_INTEGER interval{};
            interval.QuadPart = -ticks;
            if (!SetWaitableTimer(timer.value, &interval, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(timer.value, 5000) != WAIT_OBJECT_0) return 3;
        }
        double lag = duration<double, std::milli>(Clock::now()-due).count();
        if (lag > 10) ++lateInputs;
        maxInputLag = std::max(maxInputLag, lag);
        audio->drain();
        float samples[960];
        for (unsigned i = 0; i < 480; ++i) {
            seed = seed * 1664525u + 1013904223u;
            double t = (index % 100 * 480 + i) / 48000.;
            samples[2*i] = samples[2*i+1] = float(0.1 * std::sin(2 * std::numbers::pi * 180 * t)
                + 0.04 * (double(seed >> 8)/16777216. - 0.5));
        }
        submitted[accepted % submitted.size()] = Clock::now();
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
    auto stats = audio->stats();
    std::wcout << L"Packets " << processed << L"/" << blocks << L", DSP >10ms " << overBudget
               << L", max ms " << maxMs << L", fallback frames " << stats.fallback
               << L", expired " << stats.expired << L", queue loss " << stats.lost
               << L", underruns " << stats.underruns << L", drops " << stats.drops
               << L", nonfinite samples " << invalid << L'\n';
    std::wcout << L"Input wakeups >10ms late " << lateInputs << L", max ms " << maxInputLag
               << L", DSP queue waits >10ms " << slowDispatch << L", max ms " << maxDispatch
               << L", max submit-to-processed ms " << maxTotal << L'\n';
    processing.report(L"DSP");
    total.report(L"Submit to processed");
    bool plugins = chain.report();
    return plugins && processed == blocks && !invalid && !stats.expired && !stats.fallback &&
        !stats.lost && !stats.underruns && !stats.drops ? 0 : 2;
}
}
