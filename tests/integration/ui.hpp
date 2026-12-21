#pragma once

namespace {
void verifySettings(SettingsView& view) {
    using Primitives::ToggleButton;
    view.routingView.refresh();
    if (view.routingView.selected() || view.get<Button>(L"Apply").IsEnabled())
        throw hresult_error(E_FAIL, L"First launch requires explicit routing");
    auto& routing = view.routingView;
    routing.inputs = {{L"Test microphone", L"capture", {}}};
    routing.outputs = {{L"Test output", L"render", {}}};
    routing.populate(view.get<ComboBox>(L"MicDevice"), routing.inputs, L"capture");
    view.updateSave();
    if (view.get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Missing output");
    routing.populate(view.get<ComboBox>(L"CableDevice"), routing.outputs, L"render");
    view.updateSave();
    if (!view.get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Route selection");
    view.savedText = view.serialize();
    if (view.recovering || view.rack.rows.empty()) throw hresult_error(E_FAIL, L"Missing default chain");
    {
        auto toggle = view.rack.rows[0].FindName(L"Power").as<ToggleButton>();
        bool originalPower = toggle.IsChecked().Value();
        toggle.IsChecked(!originalPower);
        view.updateSave();
        if (!view.get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Power change");
        toggle.IsChecked(originalPower);
        view.updateSave();
        if (view.get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Power restore");
    }
    for (auto* bar : {&*view.inputMeter, &*view.outputMeter}) {
        bar->update(0, nullptr, 1000);
        bar->update(-12, nullptr, 1799);
        if (bar->status.Text() != L"-12 dB" || bar->tip.Text() != L"-12 dBFS" ||
            bar->lit != 36 || bar->cells.back().Background() != bar->peak)
            throw hresult_error(E_FAIL, L"Routing peak hold");
        bar->update(-12, nullptr, 1800);
        if (bar->cells.back().Background() != bar->idle) throw hresult_error(E_FAIL, L"Peak expiry");
        bar->update(-96, nullptr);
        if (bar->status.Text() != L"Silent") throw hresult_error(E_FAIL, L"Routing silence");
    }
    auto initialRoute = view.routingKey();
    view.get<Slider>(L"MicGain").Value(-3.5);
    if (view.routingKey() != initialRoute) throw hresult_error(E_FAIL, L"Gain changed routing");
    if (vstmic::parseSettings(view.serialize()).inputGain != -3.5) throw hresult_error(E_FAIL, L"Input gain");
    auto original = vstmic::parseSettings(view.serialize());
    auto count = original.stages.size();
    view.rack.appendEffect(0);
    if (view.routingKey() == initialRoute) throw hresult_error(E_FAIL, L"Missing routing change");
    auto& meter = view.rack.meters.back();
    meter.update(-66, nullptr);
    if (meter.lit != 6) throw hresult_error(E_FAIL, L"Meter quiet range");
    meter.update(-36, nullptr);
    if (meter.lit != 12) throw hresult_error(E_FAIL, L"Meter scale transition");
    meter.update(-12, nullptr);
    if (meter.lit != 36 || meter.tip.Text() != L"-12 dBFS") throw hresult_error(E_FAIL, L"Meter level");
    meter.update(0, nullptr);
    if (meter.lit != StageMeter::count || meter.cells.back().Background() != meter.peak)
        throw hresult_error(E_FAIL, L"Meter peak");
    meter.update(0, L"Fault");
    if (meter.lit || meter.status.Text() != L"Fault") throw hresult_error(E_FAIL, L"Meter fault");
    meter.update(-96, nullptr);
    if (meter.track.Visibility() != Visibility::Visible || meter.cells.front().Background() != meter.idle)
        throw hresult_error(E_FAIL, L"Meter reset");
    auto first = vstmic::parseSettings(view.serialize());
    if (first.stages.size() != count + 1 || first.stages.back().kind != L"highpass")
        throw hresult_error(E_FAIL, L"Append effect");
    view.rack.controls.back()[0].first.Value(93);
    if (vstmic::parseSettings(view.serialize()).stages.back().params.highPassHz != 93)
        throw hresult_error(E_FAIL, L"Edit appended effect");
    {
        view.root.Measure({910, 826});
        view.root.Arrange({0, 0, 910, 826});
        view.rack.dragging = count;
        view.rack.pointerY = -100000;
        view.rack.track(false);
        if (view.rack.target != 0 || view.rack.offsets[count].Y() >= 0 || view.rack.offsets[0].Y() <= 0)
            throw hresult_error(E_FAIL, L"Drag up layout");
        view.rack.endDrag(true);
        if (vstmic::parseSettings(view.serialize()).stages.front().params.highPassHz != 93 || view.rack.liveIndex.front() != vstmic::EngineClient::slots)
            throw hresult_error(E_FAIL, L"Move to start");
        view.rack.dragging = 0;
        view.rack.pointerY = 100000;
        view.rack.track(false);
        view.rack.endDrag(true);
        if (vstmic::parseSettings(view.serialize()).stages.back().params.highPassHz != 93) throw hresult_error(E_FAIL, L"Move to end");
    }
    view.rack.relocate(count, view.rack.stages.size());
    if (view.rack.stages.size() != count) throw hresult_error(E_FAIL, L"Remove effect");
    view.rack.stages.clear();
    view.rack.rebuild();
    if (!vstmic::parseSettings(view.serialize()).stages.empty()) throw hresult_error(E_FAIL, L"Empty chain");
}
}
