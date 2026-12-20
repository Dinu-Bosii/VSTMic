#pragma once
#include "view.hpp"
#include <optional>
#include "rack.hpp"
#include "routing.hpp"

namespace {
struct SettingsView : View {
    using Gain = vstmic::EngineClient::Gain;
    std::optional<StageMeter> inputMeter, outputMeter;
    Rack rack{*this};
    Routing routingView{*this};
    void (*restartAudio)();
    explicit SettingsView(void (*restart)()) : restartAudio(restart) {}

    // WinUI sliders can produce -0, which JSON distinguishes from 0 as text.
    static double gainDb(double db) { return db == 0 ? 0.0 : db; }

    vstmic::Session draft() {
        rack.readRows();
        vstmic::Session result;
        routingView.read(result);
        result.stages = rack.stages;
        return result;
    }

    std::string serialize() { return vstmic::serializeSettings(draft()); }

    std::string savedText;
    bool recovering = false, usingDefaults = false;
    void updateSave() {
        if (!needsCheck) return;
        needsCheck = false;
        auto button = get<Button>(L"Apply");
        if (!routingView.selected()) { button.IsEnabled(false); return; }
        try { button.IsEnabled(recovering || serialize() != savedText); }
        catch (...) { button.IsEnabled(true); }
    }

    std::string routing;
    std::string routingKey() {
        auto session = draft();
        // Gain changes are applied live without restarting the engine.
        session.inputGain = session.outputGain = 0;
        return vstmic::serializeSettings(session);
    }

    bool save() {
        auto text = serialize();
        vstmic::saveSettings(vstmic::settingsPath(), text);
        if (recovering) {
            engine.setGain(Gain::input, get<Slider>(L"MicGain").Value());
            engine.setGain(Gain::output, get<Slider>(L"CableGain").Value());
        }
        auto next = routingKey();
        if (!recovering && routing == next && engine.active()) return false;
        restartAudio();
        routing = next;
        return true;
    }

    void bind() {
        vstmic::Session s;
        try { s = vstmic::reviewSettings(vstmic::settingsPath(), recovering); }
        catch (...) { recovering = usingDefaults = true; s = vstmic::parseSettings("{}"); }
        bind(s);
    }

    void bind(const vstmic::Session& s) {
        rack.stages = s.stages;
        rack.syncRows();
        inputMeter.emplace(get<Grid>(L"MicMeter"), get<TextBlock>(L"MicLevel"));
        outputMeter.emplace(get<Grid>(L"CableMeter"), get<TextBlock>(L"CableLevel"));
        auto bindGain = [&](const wchar_t* name, double saved, Gain side) {
            auto slider = get<Slider>(name);
            slider.Value(recovering ? saved : engine.gain(side, saved));
            slider.DoubleTapped([](auto const& sender, Input::DoubleTappedRoutedEventArgs const& args) {
                sender.template as<Slider>().Value(0);
                args.Handled(true);
            });
            slider.ValueChanged([this, side](auto const& sender, auto&&) {
                needsCheck = true;
                if (!recovering) engine.setGain(side, sender.template as<Slider>().Value());
            });
        };
        bindGain(L"MicGain", s.inputGain, Gain::input);
        bindGain(L"CableGain", s.outputGain, Gain::output);
        routingView.devices(s.input, s.output);
        rack.discover();
        rack.rebuild();
        if (routingView.selected()) {
            routing = routingKey();
            auto baseline = draft();
            baseline.inputGain = s.inputGain;
            baseline.outputGain = s.outputGain;
            savedText = vstmic::serializeSettings(baseline);
        }
        for (auto key : {L"MicDevice", L"CableDevice"})
            get<ComboBox>(key).SelectionChanged([this](auto&&, auto&&){ needsCheck = true; });
        get<Button>(L"Refresh").Click([this](auto&&, auto&&) {
            try {
                routingView.refresh();
            } catch (...) { notifyError(L"Could not refresh devices."); }
        });
        get<Button>(L"Add").Click([this](auto&&, auto&&) { rack.showPicker(); });
        get<Button>(L"Apply").Click([this](auto&&, auto&&) {
            try {
                save();
                recovering = usingDefaults = false;
                rack.syncRows();
                savedText = serialize();
                needsCheck = true;
                updateSave();
                notifyError(L"");
            } catch (const std::runtime_error&) { notifyError(L"Could not save settings. Check the configuration folder."); }
            catch (...) { notifyError(L"Check devices, feedback loops and effect values."); }
        });
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").Click([this](auto&&, auto&&) { engine.toggleMute(); });
        get<ToggleButton>(L"Bypass").Click([this](auto&&, auto&&) { engine.toggleBypass(); });
        refresh();
    }
    void refresh() {
        rack.track(true);
        updateSave();
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").IsChecked(engine.muted());
        get<ToggleButton>(L"Bypass").IsChecked(engine.bypassed());
        auto gainText = [&](const wchar_t* slider, const wchar_t* label) {
            wchar_t text[32]{};
            auto control = get<Slider>(slider);
            auto value = get<TextBlock>(label);
            swprintf_s(text, L"%+.1f dB", gainDb(control.Value()));
            value.Text(text);
            double fraction = (control.Value() - control.Minimum()) / (control.Maximum() - control.Minimum());
            double left = 10 + fraction * (control.ActualWidth() - 20) - value.Width() / 2;
            value.Margin({std::clamp(left, 0., std::max(0., control.ActualWidth() - value.Width())), 0, 0, 0});
        };
        gainText(L"MicGain", L"MicGainText");
        gainText(L"CableGain", L"CableGainText");
        inputMeter->update(engine.inputDb(), nullptr);
        outputMeter->update(engine.outputDb(), nullptr);
        rack.refreshLevels();
        auto status = engine.status();
        if (recovering)
            status = {usingDefaults ? L"Invalid settings · review defaults before saving" :
                                      L"Review backup routing before saving", 0xf6b15c};
        if (GetTickCount64() < errorUntil && !errorText.empty())
            status = {errorText.c_str(), 0xf57373};
        if (lastColor != status.rgb) {
            auto rgb = lastColor = status.rgb;
            get<Border>(L"Indicator").Background(Media::SolidColorBrush(
                winrt::Windows::UI::Color{255, BYTE(rgb >> 16), BYTE(rgb >> 8), BYTE(rgb)}));
        }
        get<TextBlock>(L"Status").Text(status.text);
    }
};
}
