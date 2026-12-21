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
    std::filesystem::path destination = vstmic::settingsPath();
    ULONGLONG saveAt = 0;
    LONG devicesSeen = 0, appliedGeneration = 0;
    bool saveFailed = false;
    std::optional<LONG> retiring;
    std::string routing;
    std::vector<vstmic::Stage> applied;

    static std::string routingKey(vstmic::Session session) {
        session.inputGain = session.outputGain = 0;
        for (size_t i = 0; i < session.stages.size() && i < vstmic::EngineClient::slots; ++i)
            session.stages[i].params = {};
        return vstmic::serializeSettings(session);
    }
    std::string routingKey() { return routingKey(draft()); }

    void publish(const vstmic::Session& session) {
        auto generation = engine.generation();
        if (retiring == generation || recovering || !engine.active() || routingKey(session) != routing ||
            session.stages.size() != applied.size()) return;
        for (size_t i = 0; i < applied.size(); ++i) {
            const auto& stage = session.stages[i];
            if (!stage.enabled || stage.kind == L"vst3") continue;
            for (auto& f : vstmic::fields) {
                if (f.kind == stage.kind && (generation != appliedGeneration ||
                    stage.params.*f.value != applied[i].params.*f.value)) {
                    if (!engine.adjust(i, stage.params, generation)) return;
                    applied[i].params = stage.params;
                    break;
                }
            }
        }
        appliedGeneration = generation;
    }

    void updateSave(ULONGLONG now = GetTickCount64()) {
        if (!needsCheck) return;
        needsCheck = false;
        saveAt = 0;
        auto button = get<Button>(L"Apply");
        button.IsEnabled(false);
        button.Visibility(Visibility::Collapsed);
        saveFailed = false;
        if (engine.preview() || !routingView.selected()) return;
        try {
            auto session = draft();
            publish(session);
            notifyError(L"");
            if (!recovering && vstmic::serializeSettings(session) == savedText) return;
            button.IsEnabled(true);
            if (recovering) {
                button.Content(box_value(L"Save recovery"));
                button.Visibility(Visibility::Visible);
            } else saveAt = now + 700;
        } catch (...) { notifyError(L"Check devices, feedback loops and effect values."); }
    }

    bool commit(const std::filesystem::path& path, bool closing = false) {
        saveAt = 0;
        try {
            auto session = draft();
            auto text = vstmic::serializeSettings(session);
            auto next = routingKey(session);
            vstmic::saveSettings(path, text);
            if (recovering) {
                engine.setGain(Gain::input, session.inputGain);
                engine.setGain(Gain::output, session.outputGain);
            }
            if (!closing) {
                if (recovering || routing != next || !engine.active()) {
                    retiring = engine.generation();
                    restartAudio();
                } else publish(session);
            }
            recovering = usingDefaults = false;
            routing = std::move(next);
            applied = session.stages;
            rack.syncRows();
            savedText = std::move(text);
            needsCheck = true;
            updateSave();
            notifyError(L"");
            return true;
        } catch (...) {
            saveFailed = true;
            notifyError(L"Save failed · check settings and folder permissions");
            auto retry = get<Button>(L"Apply");
            retry.Content(box_value(L"Retry save"));
            retry.Visibility(Visibility::Visible);
            retry.IsEnabled(true);
            return false;
        }
    }

    void saveIfDue(ULONGLONG now) {
        if (saveAt && now >= saveAt) commit(destination);
    }

    void flushOnClose() {
        updateSave();
        if (!engine.preview() && !recovering && (saveAt || saveFailed) && !commit(destination, true))
            MessageBoxW(nullptr, L"Settings could not be saved. Check folder permissions.", L"VSTMic", MB_ICONWARNING);
    }

    void bind() {
        vstmic::Session s;
        try { s = vstmic::reviewSettings(vstmic::settingsPath(), recovering); }
        catch (...) { recovering = usingDefaults = true; s = vstmic::parseSettings("{}"); }
        bind(s);
    }

    void bind(const vstmic::Session& s) {
        appliedGeneration = engine.generation();
        devicesSeen = engine.deviceRevision();
        applied = s.stages;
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
        routingView.watchSelections();
        get<Button>(L"Refresh").Click([this](auto&&, auto&&) {
            try {
                routingView.refresh();
            } catch (...) { notifyError(L"Could not refresh devices."); }
        });
        get<Button>(L"Add").Click([this](auto&&, auto&&) { rack.showPicker(); });
        get<Button>(L"Apply").Click([this](auto&&, auto&&) { commit(destination); });
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").Click([this](auto&&, auto&&) { engine.toggleMute(); });
        get<ToggleButton>(L"Bypass").Click([this](auto&&, auto&&) { engine.toggleBypass(); });
        refresh();
    }
    void refresh() {
        rack.track(true);
        if (retiring && engine.active() && engine.generation() != *retiring) {
            retiring.reset();
            needsCheck = true;
        }
        auto revision = engine.deviceRevision();
        if (revision != devicesSeen && !get<ComboBox>(L"MicDevice").IsDropDownOpen() &&
            !get<ComboBox>(L"CableDevice").IsDropDownOpen()) {
            devicesSeen = revision;
            try { routingView.refresh(); }
            catch (...) { notifyError(L"Could not refresh devices."); }
        }
        updateSave();
        saveIfDue(GetTickCount64());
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
        if (saveFailed) status = {L"Changes not saved · retry", 0xf57373};
        if (saveAt) status = {L"Saving changes…", 0xf6b15c};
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
