#pragma once
#include "audio/buffer.hpp"
#include "dsp/gain.hpp"
#include "dsp/meter.hpp"
#include "audio/pipeline.hpp"
#include "ipc/control.hpp"
#include "ipc/channel.hpp"

namespace vstmic {
// Only processOne runs on the DSP thread. The I/O thread owns the dry
// timeline and merges completed results without waiting for processing.
class AudioTransport {
    State& state;
    Pipeline<Block::limit> queue;
    Buffer buffer{1440};
    std::array<float, Block::limit * 2> scratch{};
    Gain inGain, outGain;
    PeakMeter inputWindow, outputWindow;
    unsigned renderFrames = 0;
    float inputPeak = 0, outputPeak = 0;
    size_t lost = 0, expired = 0;
public:
    explicit AudioTransport(State& shared) : state(shared) {}

    template<class Wake>
    void submit(const float* samples, unsigned frames, Wake wake) {
        while (frames) {
            unsigned n = std::min(frames, Block::limit);
            if (samples) std::copy_n(samples, 2*n, scratch.data());
            else std::fill_n(scratch.data(), 2*n, 0.f);
            inGain.apply(scratch.data(), n, state.inputGain);
            inputWindow.observe(scratch.data(), n);
            if (state.mute) std::fill_n(scratch.data(), 2*n, 0.f);
            auto start = buffer.position();
            buffer.push(scratch.data(), n, 2);
            state.captured.increment();
            if (queue.submit(scratch.data(), n, start)) wake();
            else { lost += n; state.queueLost = LONG(lost); }
            if (samples) samples += n*2;
            frames -= n;
        }
    }

    template<class Process>
    bool processOne(Process&& process) {
        return queue.processOne(process);
    }

    void drain() {
        queue.drain([&](const float* samples, unsigned n, size_t start, unsigned latency) {
            if (!buffer.complete(start, samples, n, latency)) {
                expired += n;
                state.expired = LONG(expired);
            }
            state.completed.increment();
        });
    }

    // Returned data is valid until the next I/O operation.
    const float* render(unsigned frames) {
        if (frames > Block::limit) throw E_BOUNDS;
        buffer.render(scratch.data(), frames, 2, state.bypass != 0);
        state.fallbackFrames = LONG(buffer.fallback);
        state.underruns = LONG(buffer.underruns);
        outGain.apply(scratch.data(), frames, state.outputGain);
        outputWindow.observe(scratch.data(), frames);
        inputPeak = std::max(inputPeak, inputWindow.amplitude());
        outputPeak = std::max(outputPeak, outputWindow.amplitude());
        renderFrames += frames;
        if (renderFrames >= PeakMeter::interval) {
            state.dropped = LONG(buffer.drops);
            state.inputDb = inputWindow.readAndResetDb();
            state.outputDb = outputWindow.readAndResetDb();
            renderFrames = 0;
        }
        return scratch.data();
    }

    struct Stats {
        size_t fallback, lost, expired, underruns, drops;
        float inputPeak, outputPeak;
        bool healthy() const {
            return !lost && inputPeak > 0 && outputPeak > 0 && !underruns && !drops && !fallback;
        }
    };

    Stats stats() const {
        return {buffer.fallback, lost, expired, buffer.underruns, buffer.drops, inputPeak, outputPeak};
    }
};
}
