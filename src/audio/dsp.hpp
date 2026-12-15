#pragma once
#include <algorithm>
#include <cmath>
#include <numbers>

namespace vstmic {
struct Settings {
    double highPassHz = 80;
    double shelfHz = 7500;
    double shelfDb = -3;
    double thresholdDb = -18;
    double ratio = 3;
    double attackMs = 10;
    double releaseMs = 120;
    double makeupDb = 0;
    bool effectA = true;
    bool effectB = true;
};

inline constexpr double rate = 48000;

class Biquad {
    double b0, b1, b2, a1, a2;
    struct State { double x = 0, y = 0; };
    State state[2]{};

    Biquad(double p, double q, double r, double d, double e, double f)
        : b0(p/d), b1(q/d), b2(r/d), a1(e/d), a2(f/d) {}

public:
    static Biquad highPass(double hz) {
        if (hz == 0) return {1, 0, 0, 1, 0, 0};
        const double w = 2 * std::numbers::pi * hz / rate;
        const double c = std::cos(w);
        const double alpha = std::sin(w) / std::numbers::sqrt2;
        return {(1+c)/2, -1-c, (1+c)/2, 1+alpha, -2*c, 1-alpha};
    }

    static Biquad highShelf(double hz, double db) {
        if (db == 0) return {1, 0, 0, 1, 0, 0};
        const double w = 2 * std::numbers::pi * hz / rate;
        const double a = std::pow(10.0, db / 40);
        const double c = std::cos(w);
        const double t = std::sqrt(2*a) * std::sin(w);
        const double u = a + 1, v = a - 1;
        return {a*(u+v*c+t), -2*a*(v+u*c), a*(u+v*c-t),
                u-v*c+t, 2*(v-u*c), u-v*c-t};
    }

    void apply(float* stereo, unsigned frames) {
        for (unsigned i = 0; i < frames * 2; ++i) {
            auto& s = state[i % 2];
            const double input = stereo[i];
            const double output = b0 * input + s.x;
            s.x = b1 * input - a1 * output + s.y;
            s.y = b2 * input - a2 * output;
            stereo[i] = float(output);
        }
        for (auto& s : state)
            if (std::abs(s.x) + std::abs(s.y) < 1e-25) s = {};
    }
};

class Compressor {
    double threshold, slope, attack, release, makeup;
    double envelope = 0;
    static double coefficient(double ms) { return std::exp(-1000 / (ms * rate)); }

public:
    explicit Compressor(const Settings& s)
        : threshold(std::pow(10., s.thresholdDb / 20)), slope(1 / s.ratio - 1),
          attack(coefficient(s.attackMs)), release(coefficient(s.releaseMs)),
          makeup(std::pow(10., s.makeupDb / 20)) {}

    void apply(float* stereo, unsigned frames) {
        for (unsigned i = 0; i < frames * 2; i += 2) {
            const double level = std::max(std::abs(stereo[i]), std::abs(stereo[i+1]));
            const double coeff = level > envelope ? attack : release;
            envelope = level + (envelope - level) * coeff;
            const double gain = makeup * (envelope > threshold ? std::pow(envelope / threshold, slope) : 1);
            stereo[i] = float(stereo[i] * gain);
            stereo[i+1] = float(stereo[i+1] * gain);
        }
        if (envelope < 1e-25) envelope = 0;
    }
};
}
