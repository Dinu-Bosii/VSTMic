#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <iostream>
#include <string>
#include <vector>
#include "audio/buffer.hpp"

#include "audio/priority.hpp"

using Microsoft::WRL::ComPtr;
using namespace std::literals;

inline void check(HRESULT hr) {
    if (FAILED(hr)) throw hr;
}

struct Endpoint {
    std::wstring name, id;
    ComPtr<IMMDevice> device;
};

inline std::vector<Endpoint> endpoints(IMMDeviceEnumerator* enumerator, EDataFlow flow) {
    ComPtr<IMMDeviceCollection> collection;
    check(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection));
    UINT n;
    check(collection->GetCount(&n));
    std::vector<Endpoint> list;
    for (UINT i = 0; i < n; ++i) {
        Endpoint e;
        check(collection->Item(i, &e.device));
        LPWSTR id = nullptr;
        check(e.device->GetId(&id));
        e.id = id;
        CoTaskMemFree(id);
        ComPtr<IPropertyStore> props;
        check(e.device->OpenPropertyStore(STGM_READ, &props));
        PROPVARIANT value{};
        check(props->GetValue(PKEY_Device_FriendlyName, &value));
        if (value.vt == VT_LPWSTR) e.name = value.pwszVal;
        PropVariantClear(&value);
        list.push_back(std::move(e));
    }
    return list;
}

inline IMMDevice* selectDevice(const std::vector<Endpoint>& devices, std::wstring_view name) {
    IMMDevice* match = nullptr;
    for (auto& e : devices) {
        if (e.name != name && e.id != name) continue;
        if (match) throw E_INVALIDARG;
        match = e.device.Get();
    }
    if (!match) {
        std::wcerr << L"Unavailable endpoint: " << name << L'\n';
        throw HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    }
    return match;
}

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

inline bool feedback(std::wstring_view source, std::wstring_view destination) {
    return source.find(L"VB-Audio Virtual Cable") != source.npos &&
           destination.find(L"VB-Audio Virtual Cable") != destination.npos;
}

