#pragma once
#include <cstdint>

namespace vstmic {
// Deadlines survive notification storms and timer coalescing. A stable
// minute of stream progress starts a new series at the shortest delay.
class EngineRetry {
    unsigned failures = 0;
    uint64_t deadline = 0, healthySince = 0;
public:
    void reset() { *this = {}; }
    void interrupted() { healthySince = 0; }
    void progress(uint64_t now) {
        if (!healthySince) healthySince = now;
        if (now - healthySince >= 60000) failures = 0;
    }
    void schedule(uint64_t now) {
        constexpr unsigned delays[]{1500, 3000, 6000, 12000, 30000, 60000};
        deadline = now + delays[failures];
        if (failures + 1 < sizeof(delays)/sizeof(delays[0])) ++failures;
        interrupted();
    }
    bool pending() const { return deadline != 0; }
    bool due(uint64_t now) const { return pending() && now >= deadline; }
    void attempted() { deadline = 0; }
};
}
