#include <algorithm>
#include <cmath>
#include "platform/windows/wasapi.hpp"

// Opt-in hardware check. Send only a -48 dBFS test signal, never microphone audio.
int verifyCable() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                           IID_PPV_ARGS(&enumerator)));
    auto inputs = endpoints(enumerator.Get(), eCapture);
    auto outputs = endpoints(enumerator.Get(), eRender);
    Stream input(selectDevice(inputs, L"CABLE Output (VB-Audio Virtual Cable)"));
    Stream output(selectDevice(outputs, L"CABLE Input (VB-Audio Virtual Cable)"));
    ComPtr<IAudioCaptureClient> source;
    ComPtr<IAudioRenderClient> sink;
    check(input.client->GetService(IID_PPV_ARGS(&source)));
    check(output.client->GetService(IID_PPV_ARGS(&sink)));
    check(input.client->Start());
    check(output.client->Start());
    HANDLE events[]{input.ready.handle, output.ready.handle};
    constexpr double omega = 6.283185307179586 * 997 / 48000;
    unsigned sent = 0, received = 0;
    double x = 0, y = 0;
    auto start = GetTickCount64();
    while (GetTickCount64() - start < 1000) {
        auto wake = WaitForMultipleObjects(2, events, FALSE, 1500);
        if (wake == WAIT_OBJECT_0 + 1) {
            UINT32 padding;
            check(output.client->GetCurrentPadding(&padding));
            auto n = output.capacity - padding;
            if (!n) continue;
            BYTE* bytes;
            check(sink->GetBuffer(n, &bytes));
            auto dst = reinterpret_cast<float*>(bytes);
            for (unsigned i = 0; i < n; ++i)
                dst[2*i] = dst[2*i+1] = float(0.004 * std::sin(omega * sent++));
            check(sink->ReleaseBuffer(n, 0));
        } else if (wake == WAIT_OBJECT_0) {
            UINT32 n;
            DWORD flags;
            BYTE* bytes;
            check(source->GetBuffer(&bytes, &n, &flags, nullptr, nullptr));
            if (!n) continue;
            for (unsigned i = 0; i < n; ++i) {
                double sample = flags & AUDCLNT_BUFFERFLAGS_SILENT ? 0 : reinterpret_cast<float*>(bytes)[2*i];
                x += sample * std::cos(omega * received);
                y += sample * std::sin(omega * received++);
            }
            check(source->ReleaseBuffer(n));
        } else return 1;
    }
    double amplitude = 2 * std::hypot(x, y) / std::max(1u, received);
    std::cout << "997 Hz return amplitude: " << amplitude << ", received frames: " << received << '\n';
    return received > 24000 && amplitude > 0.0001 ? 0 : 1;
}

int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    int status = 1;
    try { status = verifyCable(); }
    catch (HRESULT error) { std::cerr << std::hex << error << '\n'; }
    CoUninitialize();
    return status;
}
