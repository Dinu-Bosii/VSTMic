#pragma once
#include "ipc/control.hpp"
#include <optional>

namespace vstmic {
// Deduplicates tray notifications while a selected endpoint stays unavailable.
class DeviceAlert {
    std::optional<Phase> lastNotified;

public:
    void reset() { lastNotified.reset(); }

    const wchar_t* update(Phase phase) {
        switch (phase) {
        case Phase::disconnectedInput:
            if (lastNotified == phase) return nullptr;
            lastNotified = phase;
            return L"Input device unavailable. Audio paused until it reconnects, or click to choose another device.";
        case Phase::disconnectedOutput:
            if (lastNotified == phase) return nullptr;
            lastNotified = phase;
            return L"Output device unavailable. Audio paused until it reconnects, or click to choose another device.";
        case Phase::disconnectedBoth:
            if (lastNotified == phase) return nullptr;
            lastNotified = phase;
            return L"Input and output devices unavailable. Audio paused until they reconnect, or click to choose devices.";
        case Phase::streaming:
        case Phase::loading:
        case Phase::starting:
        case Phase::setup:
            lastNotified.reset();
            return nullptr;
        default:
            return nullptr;
        }
    }
};
}
