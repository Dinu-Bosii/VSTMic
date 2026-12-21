#pragma once
#include "engine/transport.hpp"
#include <algorithm>
#include <audioclient.h>

namespace vstmic {
// Check mute after acquiring the endpoint buffer, even for audio queued before mute.
template<class Sink>
HRESULT writeOutput(Sink& sink, AudioTransport& audio, const State& state, unsigned frames, bool probe) {
    auto samples = audio.render(frames);
    BYTE* bytes;
    auto result = sink.GetBuffer(frames, &bytes);
    if (FAILED(result)) return result;
    const bool silent = probe || state.test || state.mute || state.stop;
    if (!silent) std::copy_n(samples, frames * 2, reinterpret_cast<float*>(bytes));
    return sink.ReleaseBuffer(frames, silent ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
}
}
