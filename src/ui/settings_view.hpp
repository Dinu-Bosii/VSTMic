#pragma once
#include "view.hpp"
#include "vstmic/version.h"
#include <optional>
#include "rack.hpp"
#include "routing.hpp"
#include "metrics.hpp"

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
    bool recovering = false, usingDefaults = false, importing = false;
    bool lastMuted = false, lastBypassed = false, controlsSynced = false;
    bool showMetrics = false, lastFooterActive = false;
    ULONGLONG lastMetricsAt = 0;
    ProcessMetrics metrics;
    ProcessMetrics::Snapshot lastMetricsSnap{};
    std::wstring lastStatusText, lastFooterText, lastFooterTip;
    std::filesystem::path destination = vstmic::settingsPath();
    std::filesystem::path stateDir = vstmic::pluginStateDir();
    std::unordered_map<std::wstring, std::vector<unsigned char>> pendingStates;
    ULONGLONG saveAt = 0;
    LONG devicesSeen = 0, appliedGeneration = 0;
    bool saveFailed = false;
    std::optional<LONG> retiring;

    struct StageKey {
        std::wstring kind, path, id;
        bool enabled = true;
        bool operator==(const StageKey&) const = default;
    };
    struct RoutingKey {
        std::wstring input, output;
        std::vector<StageKey> stages;
        bool operator==(const RoutingKey&) const = default;
    };
    RoutingKey routing;
    std::vector<vstmic::Stage> applied;

    static RoutingKey routingKey(const vstmic::Session& session) {
        RoutingKey key{session.input, session.output, {}};
        key.stages.reserve(session.stages.size());
        for (size_t i = 0; i < session.stages.size(); ++i) {
            const auto& stage = session.stages[i];
            key.stages.push_back({stage.kind, stage.path, stage.id,
                                  i < vstmic::EngineClient::slots ? true : stage.enabled});
        }
        return key;
    }
    RoutingKey routingKey() { return routingKey(draft()); }

    void publish(const vstmic::Session& session) {
        auto generation = engine.generation();
        if (retiring == generation || recovering || !engine.active() || routingKey(session) != routing ||
            session.stages.size() != applied.size()) return;
        for (size_t i = 0; i < applied.size() && i < vstmic::EngineClient::slots; ++i) {
            const auto& stage = session.stages[i];
            const bool reenabled = stage.enabled && !applied[i].enabled;
            if (stage.enabled && stage.kind != L"vst3") {
                bool changed = reenabled || generation != appliedGeneration;
                if (!changed) {
                    for (auto& f : vstmic::fields) {
                        if (f.kind == stage.kind && stage.params.*f.value != applied[i].params.*f.value) {
                            changed = true;
                            break;
                        }
                    }
                }
                if (changed) {
                    if (!engine.adjust(i, stage.params, generation)) continue;
                    applied[i].params = stage.params;
                }
            }
            if (generation != appliedGeneration || stage.enabled != applied[i].enabled) {
                if (!engine.setStageEnabled(i, stage.enabled, generation)) continue;
                applied[i].enabled = stage.enabled;
                if (i < rack.liveEnabled.size()) rack.liveEnabled[i] = stage.enabled;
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
        std::vector<std::filesystem::path> written;
        try {
            auto session = draft();
            auto text = vstmic::serializeSettings(session);
            auto next = routingKey(session);
            if (!pendingStates.empty()) {
                for (const auto& stage : session.stages) {
                    if (stage.kind != L"vst3" || stage.id.empty()) continue;
                    auto it = pendingStates.find(stage.id);
                    if (it == pendingStates.end() || it->second.empty()) continue;
                    std::filesystem::create_directories(stateDir);
                    auto snap = stateDir / (stage.id + L".bin");
                    std::ofstream out(snap, std::ios::binary | std::ios::trunc);
                    out.write(reinterpret_cast<const char*>(it->second.data()),
                              static_cast<std::streamsize>(it->second.size()));
                    out.close();
                    if (!out) throw std::runtime_error("Cannot write plugin snapshot");
                    written.push_back(snap);
                }
            }
            vstmic::saveSettings(path, text);
            pendingStates.clear();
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
            std::error_code ec;
            for (const auto& p : written) std::filesystem::remove(p, ec);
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

    bool exportConfig(const std::filesystem::path& file, const std::filesystem::path& dir = {}) {
        const auto& targetDir = dir.empty() ? stateDir : dir;
        try {
            rack.readRows();
            vstmic::Session snapshot;
            snapshot.inputGain = gainDb(get<Slider>(L"MicGain").Value());
            snapshot.outputGain = gainDb(get<Slider>(L"CableGain").Value());
            snapshot.stages = rack.stages;
            vstmic::exportPreset(file, snapshot, targetDir);
            notifyError(L"");
            return true;
        } catch (...) {
            notifyError(L"Could not export configuration.");
            return false;
        }
    }

    bool importConfig(const std::filesystem::path& file, const std::filesystem::path& dir = {}) {
        const auto& targetDir = dir.empty() ? stateDir : dir;
        std::vector<std::filesystem::path> written;
        auto cleanup = [&] {
            std::error_code ec;
            for (const auto& p : written) std::filesystem::remove(p, ec);
        };
        vstmic::Preset preset;
        try { preset = vstmic::importPreset(file); }
        catch (...) {
            notifyError(L"Invalid configuration file.");
            return false;
        }
        rack.discover();
        auto resolvePlugin = [&](const std::wstring& filename, bool& found) -> std::wstring {
            for (const auto& item : rack.catalog) {
                if (item.kind == L"vst3" &&
                    !_wcsicmp(std::filesystem::path(item.path).filename().c_str(), filename.c_str())) {
                    found = true;
                    return item.path;
                }
            }
            for (const auto& existing : rack.stages) {
                std::error_code ec;
                if (existing.kind == L"vst3" && std::filesystem::exists(existing.path, ec) &&
                    !_wcsicmp(std::filesystem::path(existing.path).filename().c_str(), filename.c_str())) {
                    found = true;
                    return existing.path;
                }
            }
            found = false;
            wchar_t base[32768]{};
            std::filesystem::path dir = GetEnvironmentVariableW(L"CommonProgramFiles", base, 32768)
                ? std::filesystem::path(base) / L"VST3"
                : std::filesystem::path(L"C:\\Program Files\\Common Files\\VST3");
            return (dir / filename).wstring();
        };

        const bool willCommit = !engine.preview() && !recovering && routingView.selected();
        std::vector<vstmic::Stage> nextStages;
        std::unordered_map<std::wstring, std::vector<unsigned char>> nextPending;
        nextStages.reserve(preset.stages.size());
        size_t missing = 0;
        try {
            for (const auto& item : preset.stages) {
                vstmic::Stage stage = item.stage;
                if (stage.kind == L"vst3") {
                    bool found = false;
                    stage.path = resolvePlugin(item.stage.path, found);
                    if (!found) ++missing;
                    stage.id = vstmic::newGuidString();
                    if (!item.state.empty()) {
                        if (willCommit) {
                            std::filesystem::create_directories(targetDir);
                            auto snap = targetDir / (stage.id + L".bin");
                            std::ofstream out(snap, std::ios::binary | std::ios::trunc);
                            out.write(reinterpret_cast<const char*>(item.state.data()),
                                      static_cast<std::streamsize>(item.state.size()));
                            out.close();
                            if (!out) throw std::runtime_error("Cannot write plugin snapshot");
                            written.push_back(snap);
                        } else {
                            nextPending[stage.id] = item.state;
                        }
                    }
                }
                nextStages.push_back(std::move(stage));
            }
        } catch (...) {
            cleanup();
            notifyError(L"Could not import plugin state.");
            return false;
        }

        try { rack.readRows(); } catch (...) {}
        auto prevStages = rack.stages;
        auto prevLive = rack.liveIndex;
        auto prevPending = pendingStates;
        auto prevIn = get<Slider>(L"MicGain").Value();
        auto prevOut = get<Slider>(L"CableGain").Value();
        auto restore = [&] {
            cleanup();
            importing = true;
            rack.stages = std::move(prevStages);
            rack.liveIndex = std::move(prevLive);
            pendingStates = std::move(prevPending);
            get<Slider>(L"MicGain").Value(prevIn);
            get<Slider>(L"CableGain").Value(prevOut);
            rack.rebuild();
            importing = false;
            saveFailed = false;
            needsCheck = true;
            updateSave();
        };

        importing = true;
        try {
            rack.stages = std::move(nextStages);
            rack.liveIndex.assign(rack.stages.size(), vstmic::EngineClient::slots);
            pendingStates = willCommit ? std::unordered_map<std::wstring, std::vector<unsigned char>>{}
                                       : std::move(nextPending);
            get<Slider>(L"MicGain").Value(preset.inputGain);
            get<Slider>(L"CableGain").Value(preset.outputGain);
            rack.rebuild();
        } catch (...) {
            restore();
            notifyError(L"Import failed · previous settings restored");
            return false;
        }
        importing = false;

        if (willCommit) {
            if (!commit(destination)) {
                restore();
                notifyError(L"Import failed · previous settings restored");
                return false;
            }
            engine.setGain(Gain::input, preset.inputGain);
            engine.setGain(Gain::output, preset.outputGain);
        }
        if (missing) {
            auto msg = L"Imported · " + std::to_wstring(missing) +
                       (missing == 1 ? L" plugin missing" : L" plugins missing");
            notifyError(msg.c_str());
        } else notifyError(L"");
        return true;
    }

    void resetPluginInstance(size_t live, const std::wstring& id,
                             const std::filesystem::path& dir = {}) {
        const auto& targetDir = dir.empty() ? stateDir : dir;
        if (engine.preview() || id.empty()) return;
        pendingStates.erase(id);
        engine.discardEditorState(live);
        std::error_code ec;
        for (auto ext : {L".bin", L".bin.bak", L".bin.tmp"})
            std::filesystem::remove(targetDir / (id + ext), ec);
        if (engine.active()) {
            retiring = engine.generation();
            restartAudio();
        }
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
        auto bindGain = [&](const wchar_t* name, const wchar_t* label, double saved, Gain side) {
            auto slider = get<Slider>(name);
            slider.Value(recovering ? saved : engine.gain(side, saved));
            slider.DoubleTapped([](auto const& sender, Input::DoubleTappedRoutedEventArgs const& args) {
                sender.template as<Slider>().Value(0);
                args.Handled(true);
            });
            slider.ValueChanged([this, name, label, side](auto const& sender, auto&&) {
                needsCheck = true;
                if (!recovering && !importing) engine.setGain(side, sender.template as<Slider>().Value());
                updateGainLabel(name, label);
            });
            slider.SizeChanged([this, name, label](auto&&, auto&&) {
                updateGainLabel(name, label);
            });
            updateGainLabel(name, label);
        };
        bindGain(L"MicGain", L"MicGainText", s.inputGain, Gain::input);
        bindGain(L"CableGain", L"CableGainText", s.outputGain, Gain::output);
        routingView.devices(s.input, s.output);
        rack.onResetPlugin = [this](size_t live, const std::wstring& id) {
            resetPluginInstance(live, id);
        };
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
        {
            MenuFlyout chainMenu;
            MenuFlyoutItem importItem, exportItem;
            importItem.Text(L"Import config…");
            exportItem.Text(L"Export config…");
            importItem.Click([this](auto&&, auto&&) {
                wchar_t file[32768]{};
                OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
                dialog.hwndOwner = GetActiveWindow();
                dialog.lpstrFile = file;
                dialog.nMaxFile = 32768;
                dialog.lpstrFilter = L"VSTMic config (*.vstmic.json)\0*.vstmic.json\0JSON files (*.json)\0*.json\0\0";
                dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
                if (GetOpenFileNameW(&dialog)) importConfig(file);
            });
            exportItem.Click([this](auto&&, auto&&) {
                wchar_t file[32768]{L"VSTMic.vstmic.json"};
                OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
                dialog.hwndOwner = GetActiveWindow();
                dialog.lpstrFile = file;
                dialog.nMaxFile = 32768;
                dialog.lpstrFilter = L"VSTMic config (*.vstmic.json)\0*.vstmic.json\0JSON files (*.json)\0*.json\0\0";
                dialog.lpstrDefExt = L"json";
                dialog.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
                if (GetSaveFileNameW(&dialog)) exportConfig(file);
            });
            chainMenu.Items().Append(importItem);
            chainMenu.Items().Append(exportItem);
            get<Button>(L"ChainMenu").Flyout(chainMenu);
        }
        get<Button>(L"Apply").Click([this](auto&&, auto&&) { commit(destination); });
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").Click([this](auto&&, auto&&) { engine.toggleMute(); });
        get<ToggleButton>(L"Bypass").Click([this](auto&&, auto&&) { engine.toggleBypass(); });
        showMetrics = !engine.preview() && ProcessMetrics::loadPreference();
        get<Button>(L"FooterToggle").Click([this](auto&&, auto&&) {
            toggleFooterMode();
        });
        updateFooter(true);
        refresh();
    }
    void updateGainLabel(const wchar_t* slider, const wchar_t* label) {
        wchar_t text[32]{};
        auto control = get<Slider>(slider);
        auto value = get<TextBlock>(label);
        swprintf_s(text, L"%+.1f dB", gainDb(control.Value()));
        value.Text(text);
        double fraction = (control.Value() - control.Minimum()) / (control.Maximum() - control.Minimum());
        double left = 10 + fraction * (control.ActualWidth() - 20) - value.Width() / 2;
        value.Margin({std::clamp(left, 0., std::max(0., control.ActualWidth() - value.Width())), 0, 0, 0});
    }

    void toggleFooterMode(bool persist = true) {
        showMetrics = !showMetrics;
        if (!showMetrics) {
            metrics.reset();
            lastMetricsAt = 0;
        }
        if (persist && !engine.preview()) ProcessMetrics::savePreference(showMetrics);
        updateFooter(true);
    }

    void updateFooter(bool force = false, ULONGLONG now = GetTickCount64()) {
        std::wstring text, tip;
        if (!showMetrics) {
            text = L"WASAPI   /   48 kHz   /   Stereo";
            tip = L"VSTMic " VSTMIC_VERSION_WSTR L" · WASAPI shared mode · 48 kHz · Stereo\nClick to show live latency, CPU, and memory";
        } else {
            const bool activeNow = engine.active();
            const bool sampleDue = force || !lastMetricsAt || now - lastMetricsAt >= 1500;
            if (!sampleDue && activeNow == lastFooterActive) return;
            lastFooterActive = activeNow;
            if (sampleDue) {
                lastMetricsAt = now;
                lastMetricsSnap = metrics.sample(now);
            }
            const auto& snap = lastMetricsSnap;
            wchar_t cpuBuf[32]{};
            if (snap.hasCpu) swprintf_s(cpuBuf, L"%.1f%% CPU", snap.cpuPercent);
            else wcscpy_s(cpuBuf, L"--% CPU");
            wchar_t memBuf[32]{};
            swprintf_s(memBuf, L"%.0f MB", snap.privateMiB);
            wchar_t wsBuf[32]{};
            swprintf_s(wsBuf, L"%.0f MB", snap.workingSetMiB);

            if (engine.active()) {
                auto lat = engine.latencyInfo();
                double pluginMs = lat.pluginFrames / 48.0;
                double estMs = 30.0 + pluginMs;
                wchar_t latBuf[32]{};
                swprintf_s(latBuf, L"~%.0f ms est", estMs);
                text = std::wstring(latBuf) + L"   /   " + cpuBuf + L"   /   " + memBuf;
                wchar_t tipBuf[320]{};
                const wchar_t* tag = !lat.pluginCount ? L"no VST3s" :
                                     lat.allMeasured ? L"measured" : L"includes unconfirmed";
                swprintf_s(tipBuf,
                           L"VSTMic " VSTMIC_VERSION_WSTR L" · Estimated processing latency: ~%.1f ms (30.0 ms buffer + %.1f ms plugins, %s; excludes OS/device I/O)\n"
                           L"Processes: %u (%u VST3 workers) · %s · %s private (%s working set)\n"
                           L"Click to show audio format",
                           estMs, pluginMs, tag, snap.processes, snap.workers, cpuBuf, memBuf, wsBuf);
                tip = tipBuf;
            } else {
                text = std::wstring(L"Audio off   /   ") + cpuBuf + L"   /   " + memBuf;
                wchar_t tipBuf[256]{};
                swprintf_s(tipBuf,
                           L"VSTMic " VSTMIC_VERSION_WSTR L" · Audio engine inactive\n"
                           L"Processes: %u (%u VST3 workers) · %s · %s private (%s working set)\n"
                           L"Click to show audio format",
                           snap.processes, snap.workers, cpuBuf, memBuf, wsBuf);
                tip = tipBuf;
            }
        }
        if (lastFooterText != text) {
            lastFooterText = text;
            get<TextBlock>(L"FooterInfo").Text(text);
        }
        if (lastFooterTip != tip) {
            lastFooterTip = tip;
            ToolTipService::SetToolTip(get<Button>(L"FooterToggle"), box_value(hstring(tip)));
        }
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
        bool muted = engine.muted();
        if (!controlsSynced || muted != lastMuted) {
            lastMuted = muted;
            get<ToggleButton>(L"Mute").IsChecked(muted);
        }
        bool bypassed = engine.bypassed();
        if (!controlsSynced || bypassed != lastBypassed) {
            lastBypassed = bypassed;
            get<ToggleButton>(L"Bypass").IsChecked(bypassed);
        }
        controlsSynced = true;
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
        if (lastStatusText != status.text) {
            lastStatusText = status.text;
            get<TextBlock>(L"Status").Text(status.text);
        }
        updateFooter();
    }
};
}
