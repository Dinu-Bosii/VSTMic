#pragma once
#include "config/settings.hpp"
#include "dsp/dsp.hpp"
#include "engine/effect.hpp"
#include <variant>

namespace vstmic {
using Processor = std::variant<Biquad, Compressor, std::unique_ptr<Effect>>;

inline Processor createProcessor(const Stage& stage) {
    auto& p = stage.params;
    if (stage.kind == L"highpass") return Biquad::highPass(p.highPassHz);
    if (stage.kind == L"shelf") return Biquad::highShelf(p.shelfHz, p.shelfDb);
    if (stage.kind == L"compressor") return Compressor(p);
    if (stage.kind != L"vst3") throw std::invalid_argument("Unknown effect");
    return std::make_unique<Effect>(stage.path, L"VSTMic.Plugin.exe", stage.id, stage.enabled);
}

}
