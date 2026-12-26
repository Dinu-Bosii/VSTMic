#pragma once
#include "config/snapshot_format.hpp"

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
    auto restart = view.restartAudio;
    static unsigned restarts = 0;
    view.restartAudio = [] { ++restarts; };
    view.updateSave(1000);
    view.saveIfDue(1699);
    if (std::filesystem::exists(view.destination)) throw hresult_error(E_FAIL, L"Early autosave");
    view.saveIfDue(1700);
    if (vstmic::readSettings(view.destination).inputGain != -3.5 || restarts != 1)
        throw hresult_error(E_FAIL, L"Autosave");
    auto name = L"Local\\VSTMic.UI.Test." + std::to_wstring(GetCurrentProcessId());
    vstmic::Control peer(name.c_str(), true);
    peer.state->active = 1;
    view.engine.connect(name.c_str());
    view.rack.controls[0][0].first.Value(111);
    view.updateSave(2000);
    if (view.routingKey() != initialRoute) throw hresult_error(E_FAIL, L"Effect parameter changed routing");
    LONG seen = 0;
    vstmic::Settings values;
    if (peer.state->params[0].read(seen, values, 0))
        throw hresult_error(E_FAIL, L"Edit reached retiring engine");
    peer.state->engineGeneration.increment();
    view.refresh();
    if (!peer.state->params[0].read(seen, values, 1) || values.highPassHz != 111)
        throw hresult_error(E_FAIL, L"Live filter edit");
    peer.state->engineGeneration.increment();
    view.needsCheck = true;
    view.updateSave(2000);
    view.saveIfDue(2700);
    if (!peer.state->params[0].read(seen, values, 2) || values.highPassHz != 111 || restarts != 1)
        throw hresult_error(E_FAIL, L"Reapply live edit after restart without another restart");
    {
        auto toggle = view.rack.rows[0].FindName(L"Power").as<ToggleButton>();
        bool wasEnabled = toggle.IsChecked().Value();
        toggle.IsChecked(!wasEnabled);
        view.updateSave(2800);
        view.saveIfDue(3500);
        if (bool(peer.state->stage[0].enabled) == wasEnabled || restarts != 1)
            throw hresult_error(E_FAIL, L"Live stage toggle should not restart engine");
        // Edit built-in parameter while disabled, autosave, then re-enable: new value must be republished.
        view.rack.controls[0][0].first.Value(145);
        view.updateSave(3600);
        view.saveIfDue(4300);
        toggle.IsChecked(wasEnabled);
        view.updateSave(4400);
        view.saveIfDue(5100);
        if (bool(peer.state->stage[0].enabled) != wasEnabled || restarts != 1 ||
            !peer.state->params[0].read(seen, values, 2) || values.highPassHz != 145)
            throw hresult_error(E_FAIL, L"Re-enable should republish edited built-in parameter");
        view.rack.controls[0][0].first.Value(111);
        view.updateSave(5200);
        view.saveIfDue(5900);
    }
    view.rack.controls[0][0].first.Value(112);
    view.flushOnClose();
    if (vstmic::readSettings(view.destination).stages[0].params.highPassHz != 112)
        throw hresult_error(E_FAIL, L"Close before autosave");
    view.recovering = true;
    view.rack.controls[0][0].first.Value(113);
    view.updateSave(3000);
    view.saveIfDue(5000);
    if (vstmic::readSettings(view.destination).stages[0].params.highPassHz != 112 ||
        view.get<Button>(L"Apply").Visibility() != Visibility::Visible)
        throw hresult_error(E_FAIL, L"Recovery requires explicit approval");
    view.recovering = false;
    peer.state->phase = vstmic::Phase::preview;
    view.rack.controls[0][0].first.Value(114);
    view.flushOnClose();
    if (vstmic::readSettings(view.destination).stages[0].params.highPassHz != 112)
        throw hresult_error(E_FAIL, L"Preview wrote settings");
    peer.state->phase = vstmic::Phase::streaming;
    if (view.commit(view.destination / "invalid.json") ||
        view.get<Button>(L"Apply").Visibility() != Visibility::Visible)
        throw hresult_error(E_FAIL, L"Missing save retry");
    view.rack.controls[0][0].first.Value(112);
    view.updateSave();
    view.restartAudio = restart;
    std::filesystem::remove(view.destination);
    std::filesystem::remove(view.destination.wstring() + L".bak");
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
    {
        auto toggle = view.rack.rows[count].FindName(L"Power").as<ToggleButton>();
        toggle.IsChecked(false);
        view.rack.resetBuiltin(count);
        auto after = vstmic::parseSettings(view.serialize()).stages.back();
        if (after.params.highPassHz != 80 || after.enabled) throw hresult_error(E_FAIL, L"Built-in reset");
        auto stateDir = std::filesystem::temp_directory_path() /
            (L"vstmic-reset-" + std::to_wstring(GetCurrentProcessId()));
        std::filesystem::create_directories(stateDir);
        std::ofstream(stateDir / L"inst-a.bin") << "a";
        std::ofstream(stateDir / L"inst-a.bin.bak") << "a";
        std::ofstream(stateDir / L"inst-b.bin") << "b";
        auto prevRestart = view.restartAudio;
        static unsigned resetRestarts = 0;
        resetRestarts = 0;
        view.restartAudio = [] { ++resetRestarts; };
        view.resetPluginInstance(vstmic::EngineClient::slots, L"inst-a", stateDir);
        view.restartAudio = prevRestart;
        bool ok = !std::filesystem::exists(stateDir / L"inst-a.bin") &&
                  !std::filesystem::exists(stateDir / L"inst-a.bin.bak") &&
                  std::filesystem::exists(stateDir / L"inst-b.bin") &&
                  resetRestarts == 1;
        std::filesystem::remove_all(stateDir);
        if (!ok) throw hresult_error(E_FAIL, L"Plugin instance reset isolation");
    }
    view.rack.relocate(count, view.rack.stages.size());
    if (view.rack.stages.size() != count) throw hresult_error(E_FAIL, L"Remove effect");
    {
        view.showMetrics = false;
        view.updateFooter(true, 1000);
        if (view.get<TextBlock>(L"FooterInfo").Text() != L"WASAPI   /   48 kHz   /   Stereo")
            throw hresult_error(E_FAIL, L"Footer format mode");
        view.toggleFooterMode(false);
        auto metricsText = std::wstring(view.get<TextBlock>(L"FooterInfo").Text());
        if (metricsText.find(L"ms est") == std::wstring::npos || metricsText.find(L"MB") == std::wstring::npos)
            throw hresult_error(E_FAIL, L"Footer metrics mode");
        view.toggleFooterMode(false);
        if (view.get<TextBlock>(L"FooterInfo").Text() != L"WASAPI   /   48 kHz   /   Stereo")
            throw hresult_error(E_FAIL, L"Footer toggle back");
    }
    view.rack.stages.clear();
    view.rack.rebuild();
    if (!vstmic::parseSettings(view.serialize()).stages.empty()) throw hresult_error(E_FAIL, L"Empty chain");
    {
        auto tempDir = std::filesystem::temp_directory_path() /
            (L"vstmic-import-stage-" + std::to_wstring(GetCurrentProcessId()));
        auto srcState = tempDir / L"src";
        auto dstState = tempDir / L"dst";
        auto dstSettings = tempDir / L"VSTMic.json";
        std::filesystem::create_directories(srcState);
        std::filesystem::create_directories(dstState);
        {
            vstmic::snapshot::Header h{vstmic::snapshot::currentVersion, 4, 0};
            const unsigned char payload[4]{5, 6, 7, 8};
            auto hash = vstmic::snapshot::fnv1a(vstmic::snapshot::fnv1aSeed, &h, sizeof h);
            hash = vstmic::snapshot::fnv1a(hash, payload, sizeof payload);
            std::ofstream snap(srcState / L"seed-id.bin", std::ios::binary);
            snap.write(reinterpret_cast<const char*>(&h), sizeof h);
            snap.write(reinterpret_cast<const char*>(payload), sizeof payload);
            snap.write(reinterpret_cast<const char*>(&hash), sizeof hash);
        }
        auto presetFile = tempDir / L"test.vstmic.json";
        vstmic::Session srcSession;
        srcSession.stages.push_back({L"vst3", L"C:\\NonExistent\\StagedDemo.vst3", true, {}, L"seed-id"});
        vstmic::exportPreset(presetFile, srcSession, srcState);

        auto prevStateDir = view.stateDir;
        bool prevRecovering = view.recovering;
        view.stateDir = dstState;
        view.recovering = true;
        bool imported = view.importConfig(presetFile, dstState);
        bool staged = imported && view.rack.stages.size() == 1 &&
                      view.pendingStates.size() == 1 &&
                      !std::filesystem::exists(dstState / (view.rack.stages[0].id + L".bin"));
        bool committed = staged && view.commit(dstSettings, true);
        auto savedSnap = dstState / (view.rack.stages[0].id + L".bin");
        bool persisted = committed && view.pendingStates.empty() &&
                         std::filesystem::exists(savedSnap) &&
                         std::filesystem::file_size(savedSnap) == 20;
        view.stateDir = prevStateDir;
        view.recovering = prevRecovering;
        std::filesystem::remove_all(tempDir);
        if (!persisted) throw hresult_error(E_FAIL, L"Deferred preset snapshot persistence");
    }
}
}
