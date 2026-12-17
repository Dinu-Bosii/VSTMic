#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <windowsx.h>
#include <microsoft.ui.xaml.window.h>
#include "audio/wasapi.hpp"
#undef GetCurrentTime
#include <MddBootstrap.h>
#include "engine/settings.hpp"
#include "engine/control.hpp"
#include "layout.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
namespace {
bool testing;
int uiExitCode = 1;
std::unique_ptr<vstmic::Control> control;
HWND tray;
DWORD trayPid = 0;
bool sameTray() {
    DWORD pid = 0;
    return tray && GetWindowThreadProcessId(tray, &pid) && pid == trayPid;
}
void fail(hstring message) {
    if (testing) std::wofstream("ui-test.log") << message.c_str();
    else MessageBoxW(nullptr, message.c_str(), L"VSTMic", MB_ICONERROR);
}

// The shell and keyboard also minimize windows. Only a pointer click on
// the caption's minimize button should remove the taskbar entry.
LRESULT CALLBACK caption(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCLBUTTONDOWN && w == HTMINBUTTON) {
        ShowWindow(h, SW_HIDE);
        return 0;
    }
    if (msg == WM_SYSCOMMAND && (w & 0xfff0) == SC_MINIMIZE && l != 0 && l != -1) {
        // WinUI draws its own caption buttons. Their strip is in client pixels.
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(h, &p);
        RECT client{};
        GetClientRect(h, &client);
        auto dpi = GetDpiForWindow(h);
        auto width = MulDiv(46, dpi, 96);
        RECT minimize{client.right - 3*width, 0, client.right - 2*width, MulDiv(32, dpi, 96)};
        if (PtInRect(&minimize, p)) {
            ShowWindow(h, SW_HIDE);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY) {
        RemovePropW(h, L"VSTMic.Settings");
        RemoveWindowSubclass(h, caption, id);
    }
    return DefSubclassProc(h, msg, w, l);
}

struct StageMeter {
    static constexpr int count = 48;
    Grid track;
    TextBlock status;
    TextBlock tip;
    std::vector<Border> cells;
    Media::SolidColorBrush idle{winrt::Windows::UI::Color{255,65,68,72}};
    Media::SolidColorBrush signal{winrt::Windows::UI::Color{255,105,194,149}};
    Media::SolidColorBrush high{winrt::Windows::UI::Color{255,255,170,77}};
    Media::SolidColorBrush peak{winrt::Windows::UI::Color{255,252,99,87}};
    int lit = 0;
    LONG lastDb = -96;

    // The first 12 segments cover 5 dB each. Above -36 dBFS each segment covers 1 dB.
    static constexpr int boundary(LONG db) {
        return db <= -96 ? 0 : db < -36 ? (db + 100) / 5 : count + std::min<LONG>(db, 0);
    }

    void addScale() {
        Media::SolidColorBrush ink{winrt::Windows::UI::Color{255,176,180,185}};
        Media::FontFamily font(L"Bahnschrift");
        for (int i = 0; i <= count; i += 3) {
            Border tick;
            Grid::SetRow(tick, 1);
            Grid::SetColumn(tick, i == count ? count - 1 : i);
            tick.HorizontalAlignment(i == count ? HorizontalAlignment::Right : HorizontalAlignment::Left);
            tick.VerticalAlignment(VerticalAlignment::Bottom);
            tick.Width(1);
            tick.Height(i % 6 ? 2 : 4);
            tick.Background(ink);
            track.Children().Append(tick);
        }
        for (int db : {-96, -66, -36, -30, -24, -18, -12, -6, 0}) {
            const int i = boundary(db);
            TextBlock label;
            Grid::SetRow(label, 2);
            Grid::SetColumn(label, std::clamp(i - 3, 0, count - 6));
            Grid::SetColumnSpan(label, 6);
            label.HorizontalAlignment(i == 0 ? HorizontalAlignment::Left :
                i == count ? HorizontalAlignment::Right : HorizontalAlignment::Center);
            label.FontFamily(font);
            label.FontSize(11);
            label.Foreground(ink);
            label.Text(std::to_wstring(db));
            track.Children().Append(label);
            if (i % 12) {
                track.SizeChanged([label](auto const&, SizeChangedEventArgs const& args) {
                    label.Visibility(args.NewSize().Width < 252 ? Visibility::Collapsed : Visibility::Visible);
                });
            }
        }
    }

    explicit StageMeter(FrameworkElement const& row)
        : track(row.FindName(L"Meter").as<Grid>()), status(row.FindName(L"Level").as<TextBlock>()) {
        tip.Text(L"Silent");
        ToolTipService::SetToolTip(track, tip);
        cells.reserve(count);
        for (int i = 0; i < count; ++i) {
            track.ColumnDefinitions().Append(ColumnDefinition());
            auto& cell = cells.emplace_back();
            Grid::SetColumn(cell, i);
            cell.Background(idle);
            track.Children().Append(cell);
        }
        addScale();
    }

    void update(LONG db, const wchar_t* reason) {
        if (reason) db = -96;
        status.Text(reason ? reason : L"");
        track.Visibility(reason ? Visibility::Collapsed : Visibility::Visible);
        if (db == lastDb) return;
        lastDb = db;
        tip.Text(db <= -96 ? L"Silent" : std::to_wstring(db) + L" dBFS");

        const int next = boundary(db);
        while (lit > next) cells[--lit].Background(idle);
        while (lit < next) {
            cells[lit].Background(lit >= count - 3 ? peak : lit >= count - 12 ? high : signal);
            ++lit;
        }
    }
};

struct App : ApplicationT<App, Markup::IXamlMetadataProvider> {
    XamlTypeInfo::XamlControlsXamlMetaDataProvider provider;
    Window window{nullptr};
    FrameworkElement root{nullptr};
    DispatcherTimer timer{nullptr};

    auto GetXamlType(winrt::Windows::UI::Xaml::Interop::TypeName const& t) { return provider.GetXamlType(t); }
    auto GetXamlType(hstring const& t) { return provider.GetXamlType(t); }
    auto GetXmlnsDefinitions() { return provider.GetXmlnsDefinitions(); }
    template<class T> T get(const wchar_t* id) { return root.FindName(id).as<T>(); }

    void OnLaunched(LaunchActivatedEventArgs const&) {
        try {
            Resources().MergedDictionaries().Append(XamlControlsResources());
            window = Window();
            window.Title(L"VSTMic");
            root = Markup::XamlReader::Load(layout).as<FrameworkElement>();
            window.Content(root);
            window.ExtendsContentIntoTitleBar(true);
            window.SetTitleBar(get<Grid>(L"Header"));
            window.SystemBackdrop(Media::MicaBackdrop());
            window.AppWindow().Resize({910, 826});
            HWND h{};
            check_hresult(window.as<IWindowNative>()->get_WindowHandle(&h));
            check_bool(SetPropW(h, L"VSTMic.Settings", HANDLE(1)));
            check_bool(SetWindowSubclass(h, caption, 1, 0));
            bind();
            timer = DispatcherTimer();
            timer.Interval(std::chrono::milliseconds(80));
            timer.Tick([this](auto&&, auto&&) {
                try {
                    refresh();
                    if (testing || !sameTray()) {
                        timer.Stop();
                        window.Close();
                    }
                } catch (...) { uiExitCode = 2; Exit(); }
            });
            timer.Start();
            window.Closed([this](auto&&, auto&&) {
                timer.Stop();
                if (!testing && sameTray()) PostMessageW(tray, WM_CLOSE, 0, 0);
                Exit();
            });
            if (!testing) window.Activate();
            uiExitCode = 0;
        } catch (...) { fail(to_message()); Exit(); }
    }
    std::wstring errorText;
    ULONGLONG errorUntil = 0;
    DWORD lastColor = 0;
    void notifyError(const wchar_t* message) {
        errorText = message;
        errorUntil = GetTickCount64() + 4500;
    }
#include "rack.inl"
    void appendEffect(size_t choice, bool browse = false) {
        try {
            readRows();
            auto item = catalog.at(choice);
            if (browse) {
                wchar_t file[32768]{};
                OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
                dialog.hwndOwner = GetActiveWindow();
                dialog.lpstrFile = file;
                dialog.nMaxFile = 32768;
                dialog.lpstrFilter = L"VST3 modules\0*.vst3\0\0";
                dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
                if (!GetOpenFileNameW(&dialog)) return;
                item = {L"vst3", file};
            }
            if (item.kind == L"vst3") {
                GUID id{};
                wchar_t text[40]{};
                check_hresult(CoCreateGuid(&id));
                StringFromGUID2(id, text, 40);
                item.id.assign(text+1, 36);
            }
            liveIndex.push_back(vstmic::State::slots);
            stages.push_back(std::move(item));
            rebuild();
            notifyError(L"");
        } catch (...) { notifyError(L"Could not add effect. Check your settings."); }
    }

    // WinUI sliders can produce -0, which JSON distinguishes from 0 as text.
    static double gainDb(double db) { return db == 0 ? 0.0 : db; }

    std::string serialize() {
        using namespace winrt::Windows::Data::Json;
        readRows();
        JsonObject obj;
        auto& in = inputs.at(get<ComboBox>(L"MicDevice").SelectedIndex());
        auto& out = outputs.at(get<ComboBox>(L"CableDevice").SelectedIndex());
        if (feedback(in.name, out.name)) throw hresult_invalid_argument();
        obj.SetNamedValue(L"input", JsonValue::CreateStringValue(in.id));
        obj.SetNamedValue(L"output", JsonValue::CreateStringValue(out.id));
        obj.SetNamedValue(L"inputGain", JsonValue::CreateNumberValue(gainDb(get<Slider>(L"MicGain").Value())));
        obj.SetNamedValue(L"outputGain", JsonValue::CreateNumberValue(gainDb(get<Slider>(L"CableGain").Value())));
        JsonArray array;
        for (size_t i = 0; i < stages.size(); ++i) {
            auto& stage = stages[i];
            JsonObject entry;
            entry.SetNamedValue(L"type", JsonValue::CreateStringValue(stage.kind));
            entry.SetNamedValue(L"enabled", JsonValue::CreateBooleanValue(stage.enabled));
            if (!stage.id.empty()) entry.SetNamedValue(L"id", JsonValue::CreateStringValue(stage.id));
            if (!stage.path.empty()) entry.SetNamedValue(L"path", JsonValue::CreateStringValue(stage.path));
            for (auto& [box, field] : controls[i])
                entry.SetNamedValue(field->key, JsonValue::CreateNumberValue(stage.params.*(field->value)));
            array.Append(entry);
        }
        obj.SetNamedValue(L"chain", array);
        auto text = to_string(obj.Stringify());
        vstmic::parseSettings(text);
        return text;
    }

    std::string savedText;
    bool recovering = false, usingDefaults = false;
    bool needsCheck = true;
    void updateSave() {
        if (!needsCheck) return;
        needsCheck = false;
        auto button = get<Button>(L"Apply");
        try { button.IsEnabled(recovering || serialize() != savedText); }
        catch (...) { button.IsEnabled(true); }
    }

    std::string routing;
    std::string routingKey() {
        auto obj = winrt::Windows::Data::Json::JsonObject::Parse(to_hstring(serialize()));
        obj.Remove(L"inputGain");
        obj.Remove(L"outputGain");
        return to_string(obj.Stringify());
    }

    bool save() {
        auto text = serialize();
        vstmic::saveSettings(vstmic::settingsPath(), text);
        if (recovering && control && !control->state->test) {
            control->state->inputGain = LONG(std::lround(get<Slider>(L"MicGain").Value() * 10));
            control->state->outputGain = LONG(std::lround(get<Slider>(L"CableGain").Value() * 10));
        }
        auto next = routingKey();
        if (!recovering && routing == next && control && control->state->active) return false;
        if (!sameTray() || !PostMessageW(tray, WM_APP + 4, 0, 0)) throw hresult_error(E_FAIL);
        routing = next;
        return true;
    }

    void bind() {
        vstmic::Session s;
        try { s = vstmic::reviewSettings(vstmic::settingsPath(), recovering); }
        catch (...) { recovering = usingDefaults = true; s = vstmic::parseSettings("{}"); }
        stages = s.stages;
        syncRows();
        auto bindGain = [&](const wchar_t* name, double saved, vstmic::Counter* shared) {
            auto slider = get<Slider>(name);
            slider.Value(shared && !recovering ? *shared / 10. : saved);
            slider.ValueChanged([this, shared](auto const& sender, auto&&) {
                needsCheck = true;
                if (shared && !recovering) *shared = LONG(std::lround(sender.template as<Slider>().Value() * 10));
            });
        };
        bindGain(L"MicGain", s.inputGain, control && !control->state->test ? &control->state->inputGain : nullptr);
        bindGain(L"CableGain", s.outputGain, control && !control->state->test ? &control->state->outputGain : nullptr);
        devices(s.input, s.output);
        discover();
        rebuild();
        routing = routingKey();
        auto baseline = winrt::Windows::Data::Json::JsonObject::Parse(to_hstring(serialize()));
        baseline.SetNamedValue(L"inputGain", winrt::Windows::Data::Json::JsonValue::CreateNumberValue(gainDb(s.inputGain)));
        baseline.SetNamedValue(L"outputGain", winrt::Windows::Data::Json::JsonValue::CreateNumberValue(gainDb(s.outputGain)));
        savedText = to_string(baseline.Stringify());
        for (auto key : {L"MicDevice", L"CableDevice"})
            get<ComboBox>(key).SelectionChanged([this](auto&&, auto&&){ needsCheck = true; });
        get<Button>(L"Refresh").Click([this](auto&&, auto&&) {
            try {
                auto source = inputs.at(get<ComboBox>(L"MicDevice").SelectedIndex()).id;
                auto dest = outputs.at(get<ComboBox>(L"CableDevice").SelectedIndex()).id;
                devices(source, dest);
            } catch (...) { notifyError(L"Could not refresh devices."); }
        });
        get<Button>(L"Add").Click([this](auto&&, auto&&) { showPicker(); });
        get<Button>(L"Apply").Click([this](auto&&, auto&&) {
            try {
                save();
                recovering = usingDefaults = false;
                syncRows();
                savedText = serialize();
                needsCheck = true;
                updateSave();
                notifyError(L"");
            } catch (const std::runtime_error&) { notifyError(L"Could not save settings. Check the configuration folder."); }
            catch (...) { notifyError(L"Check devices, feedback loops and effect values."); }
        });
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").Click([](auto&&, auto&&) {
            if (control) control->state->mute.toggle();
        });
        get<ToggleButton>(L"Bypass").Click([](auto&&, auto&&) {
            if (control) control->state->bypass.toggle();
        });
        if (testing) {
            if (!recovering && !rows.empty()) {
                auto toggle = rows[0].FindName(L"Power").as<ToggleButton>();
                bool originalPower = toggle.IsChecked().Value();
                toggle.IsChecked(!originalPower);
                updateSave();
                if (!get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Power change");
                toggle.IsChecked(originalPower);
                updateSave();
                if (get<Button>(L"Apply").IsEnabled()) throw hresult_error(E_FAIL, L"Power restore");
            }
            get<Slider>(L"MicGain").Value(-3.5);
            if (vstmic::parseSettings(serialize()).inputGain != -3.5) throw hresult_error(E_FAIL, L"Input gain");
            auto original = vstmic::parseSettings(serialize());
            auto count = original.stages.size();
            appendEffect(0);
            auto& meter = meters.back();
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
            auto first = vstmic::parseSettings(serialize());
            if (first.stages.size() != count + 1 || first.stages.back().kind != L"highpass")
                throw hresult_error(E_FAIL, L"Append effect");
            controls.back()[0].first.Value(93);
            if (vstmic::parseSettings(serialize()).stages.back().params.highPassHz != 93)
                throw hresult_error(E_FAIL, L"Edit appended effect");
            if (count) {
                root.Measure({910, 826});
                root.Arrange({0, 0, 910, 826});
                dragging = count;
                pointerY = -100000;
                track(false);
                if (target != 0 || offsets[count].Y() >= 0 || offsets[0].Y() <= 0)
                    throw hresult_error(E_FAIL, L"Drag up layout");
                endDrag(true);
                if (stages.front().params.highPassHz != 93 || liveIndex.front() != vstmic::State::slots)
                    throw hresult_error(E_FAIL, L"Move to start");
                dragging = 0;
                pointerY = 100000;
                track(false);
                endDrag(true);
                if (stages.back().params.highPassHz != 93) throw hresult_error(E_FAIL, L"Move to end");
            }
            relocate(count, stages.size());
            if (stages.size() != count) throw hresult_error(E_FAIL, L"Remove effect");
            stages.clear();
            rebuild();
            if (!vstmic::parseSettings(serialize()).stages.empty()) throw hresult_error(E_FAIL, L"Empty chain");
        }
        refresh();
    }
    void refresh() {
        track(true);
        updateSave();
        vstmic::State mock{};
        auto& state = control ? *control->state : mock;
        using Primitives::ToggleButton;
        get<ToggleButton>(L"Mute").IsChecked(bool(state.mute));
        get<ToggleButton>(L"Bypass").IsChecked(bool(state.bypass));
        auto gainText = [&](const wchar_t* slider, const wchar_t* label) {
            wchar_t text[32]{};
            swprintf_s(text, L"%+.1f dB", gainDb(get<Slider>(slider).Value()));
            get<TextBlock>(label).Text(text);
        };
        gainText(L"MicGain", L"MicGainText");
        gainText(L"CableGain", L"CableGainText");
        auto meter = [](Border bar, TextBlock label, LONG db) {
            bar.RenderTransform().as<Media::ScaleTransform>().ScaleX(std::clamp((double(db) + 84) / 84, 0., 1.));
            label.Text(db <= -96 ? L"Silent" : std::to_wstring(db) + L" dBFS");
        };
        meter(get<Border>(L"MicMeter"), get<TextBlock>(L"MicLevel"), state.active ? state.inputDb : -96);
        meter(get<Border>(L"CableMeter"), get<TextBlock>(L"CableLevel"),
              state.active && !state.mute && !state.test ? state.outputDb : -96);
        for (size_t i = 0; i < rows.size(); ++i) {
            size_t index = liveIndex.at(i);
            bool current = index < vstmic::State::slots && index < liveEnabled.size();
            auto slot = current ? &state.stage[index] : nullptr;
            const wchar_t* reason = !current ? L"Pending" : !liveEnabled[index] ? L"Off" :
                !state.active ? nullptr : state.bypass ? L"Bypassed" : slot->fault ? L"Fault" : nullptr;
            meters[i].update(state.active && slot ? slot->db : -96, reason);
            if (stages[i].kind == L"vst3")
                editors.at(i).IsEnabled(slot && state.active && slot->editor);
        }
        auto status = vstmic::audioStatus(state);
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

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command, int) {
    testing = std::wstring_view(command) == L"--test";
    try {
        check_hresult(MddBootstrapInitialize(0x00010007, nullptr, {}));
        init_apartment(apartment_type::single_threaded);
        if (!testing) {
            tray = FindWindowW(L"VSTMic.Tray.1", nullptr);
            if (tray) GetWindowThreadProcessId(tray, &trayPid);
            if (!trayPid || !*command) throw hresult_error(E_FAIL, L"Open VSTMic.exe to start the tray app.");
            control = std::make_unique<vstmic::Control>(command, false);
        }
        Application::Start([](auto&&) { make<App>(); });
        MddBootstrapShutdown();
    } catch (...) { fail(to_message()); }
    return uiExitCode;
}
