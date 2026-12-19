#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <iostream>
#include <string>
#include <vector>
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

inline bool feedback(std::wstring_view source, std::wstring_view destination) {
    return source.find(L"VB-Audio Virtual Cable") != source.npos &&
           destination.find(L"VB-Audio Virtual Cable") != destination.npos;
}

