#pragma once
#include "view.hpp"

namespace {
struct Routing {
    View& view;
    std::vector<Endpoint> inputs, outputs;
    explicit Routing(View& owner) : view(owner) {}
    static void populate(ComboBox box, std::vector<Endpoint>& devices, const std::wstring& chosen) {
        box.Items().Clear();
        int selected = -1;
        for (auto& e : devices) {
            if (!chosen.empty() && (e.id == chosen || e.name == chosen)) selected = int(box.Items().Size());
            box.Items().Append(box_value(hstring(e.name)));
        }
        if (selected < 0 && !chosen.empty()) {
            selected = int(devices.size());
            devices.push_back({L"Unavailable", chosen, {}});
            box.Items().Append(box_value(L"Unavailable · reconnect or select a device"));
        }
        box.SelectedIndex(selected);
    }

    void devices(std::wstring source, std::wstring destination) {
        ComPtr<IMMDeviceEnumerator> enumerator;
        check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)));
        auto in = endpoints(enumerator.Get(), eCapture);
        auto out = endpoints(enumerator.Get(), eRender);
        inputs = std::move(in);
        outputs = std::move(out);
        populate(view.get<ComboBox>(L"MicDevice"), inputs, source);
        populate(view.get<ComboBox>(L"CableDevice"), outputs, destination);
    }

    bool selected() {
        return view.get<ComboBox>(L"MicDevice").SelectedIndex() >= 0 &&
               view.get<ComboBox>(L"CableDevice").SelectedIndex() >= 0;
    }

    bool refreshing = false;
    void watchSelections() {
        for (auto key : {L"MicDevice", L"CableDevice"})
            view.get<ComboBox>(key).SelectionChanged([this](auto&&, auto&&) {
                if (!refreshing) view.needsCheck = true;
            });
    }

    void refresh() {
        auto mic = view.get<ComboBox>(L"MicDevice").SelectedIndex();
        auto out = view.get<ComboBox>(L"CableDevice").SelectedIndex();
        // Rebuilding the list raises SelectionChanged even when the IDs stay the same.
        refreshing = true;
        try {
            devices(mic < 0 ? L"" : inputs.at(mic).id, out < 0 ? L"" : outputs.at(out).id);
        } catch (...) { refreshing = false; throw; }
        refreshing = false;
    }

    void read(vstmic::Session& s) {
        if (!selected()) throw hresult_invalid_argument();
        auto& in = inputs.at(view.get<ComboBox>(L"MicDevice").SelectedIndex());
        auto& out = outputs.at(view.get<ComboBox>(L"CableDevice").SelectedIndex());
        if (feedback(in.name, out.name)) throw hresult_invalid_argument();
        s.input = in.id;
        s.output = out.id;
        s.inputGain = view.get<Slider>(L"MicGain").Value();
        s.outputGain = view.get<Slider>(L"CableGain").Value();
    }
};
}
