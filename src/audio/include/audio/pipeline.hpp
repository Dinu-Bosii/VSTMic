#pragma once
#include <array>
#include <chrono>
#include <atomic>
#include <algorithm>
#include <cstddef>

namespace vstmic {
// One I/O thread submits and drains packets in order. One DSP thread owns
// each submitted packet until it publishes the completed cursor.
template<size_t MaxFrames, size_t Capacity = 8>
class Pipeline {
    struct Packet {
        unsigned frames, latency;
        size_t start;
        std::chrono::steady_clock::time_point submittedAt;
        std::array<float, 2 * MaxFrames> samples;
    };
    std::array<Packet, Capacity> packets{};
    std::atomic<size_t> submitted{0};
    std::atomic<size_t> completed{0};
    size_t consumed = 0;

public:
    bool submit(const float* stereo, unsigned frames, size_t start = 0) {
        const auto n = submitted.load(std::memory_order_relaxed);
        if (!frames || frames > MaxFrames || n - consumed == Capacity) return false;
        auto& packet = packets[n % Capacity];
        packet.submittedAt = std::chrono::steady_clock::now();
        packet.frames = frames;
        packet.start = start;
        for (size_t i = 0; i < frames * 2; i += 2) {
            float mono = stereo ? 0.5f * (stereo[i] + stereo[i+1]) : 0;
            packet.samples[i] = packet.samples[i+1] = mono;
        }
        submitted.store(n+1, std::memory_order_release);
        return true;
    }

    template<class Process>
    bool processOne(Process&& process) {
        const auto n = completed.load(std::memory_order_relaxed);
        if (n == submitted.load(std::memory_order_acquire)) return false;
        auto& packet = packets[n % Capacity];
        packet.latency = process(packet.samples, packet.frames, packet.submittedAt);
        completed.store(n+1, std::memory_order_release);
        return true;
    }

    template<class Receive>
    void drain(Receive&& receive) {
        const auto end = completed.load(std::memory_order_acquire);
        while (consumed != end) {
            auto& packet = packets[consumed++ % Capacity];
            receive(packet.samples.data(), packet.frames, packet.start, packet.latency);
        }
    }
};
}
