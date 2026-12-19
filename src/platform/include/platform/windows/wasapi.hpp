#pragma once
#include "platform/windows/devices.hpp"
#include "platform/windows/priority.hpp"

struct Event {
    HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    Event() { if (!handle) throw HRESULT_FROM_WIN32(GetLastError()); }
    Event(const Event&) = delete;
    ~Event() { CloseHandle(handle); }
};

struct Stream {
    Event ready;
    ComPtr<IAudioClient> client;
    UINT32 capacity{};
    Stream(IMMDevice* device) {
        check(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(client.GetAddressOf())));
        WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0};
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                      AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        check(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &format, nullptr));
        check(client->SetEventHandle(ready.handle));
        check(client->GetBufferSize(&capacity));
    }
    ~Stream() { client->Stop(); }
};

template<class Submit>
inline void capture(IAudioCaptureClient* source, Submit&& submit) {
    UINT32 frames;
    check(source->GetNextPacketSize(&frames));
    while (frames) {
        BYTE* bytes;
        DWORD flags;
        check(source->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr));
        submit(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr :
                    reinterpret_cast<float*>(bytes), frames);
        check(source->ReleaseBuffer(frames));
        check(source->GetNextPacketSize(&frames));
    }
}
