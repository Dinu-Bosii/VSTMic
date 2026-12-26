#pragma once
#include "ipc/winutil.hpp"
#include "view.hpp"
#include "meter.hpp"
#include <functional>
#include <optional>

namespace {
struct Rack {
    View& view;
    explicit Rack(View& owner) : view(owner) {}
    using Stage = vstmic::Stage;
    std::vector<Stage> stages, catalog;
    std::vector<size_t> liveIndex;
    std::vector<bool> liveEnabled;
    void syncRows() {
        liveIndex.clear();
        liveEnabled.clear();
        for (size_t i = 0; i < stages.size(); ++i) {
            liveIndex.push_back(i);
            liveEnabled.push_back(stages[i].enabled);
        }
    }
    std::vector<FrameworkElement> rows;
    std::vector<StageMeter> meters;
    std::vector<std::vector<std::pair<NumberBox, const vstmic::Field*>>> controls;
    static std::wstring title(Stage const& s) {
        if (s.kind == L"highpass") return L"High-pass filter";
        if (s.kind == L"shelf") return L"High shelf";
        if (s.kind == L"compressor") return L"Compressor";
        return std::filesystem::path(s.path).stem().wstring();
    }

    void discover() {
        namespace fs = std::filesystem;
        catalog = {{L"highpass", {}}, {L"shelf", {}}, {L"compressor", {}}};
        for (auto var : {L"CommonProgramFiles", L"LOCALAPPDATA"}) {
            wchar_t base[32768]{};
            if (!GetEnvironmentVariableW(var, base, 32768)) continue;
            auto dir = fs::path(base) / (std::wstring_view(var) == L"LOCALAPPDATA" ? L"Programs/Common/VST3" : L"VST3");
            std::error_code ec;
            fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                if (_wcsicmp(it->path().extension().c_str(), L".vst3")) continue;
                it.disable_recursion_pending();
                catalog.push_back({L"vst3", it->path().wstring()});
            }
        }
        std::sort(catalog.begin()+3, catalog.end(), [](const auto& a, const auto& b) {return title(a) < title(b);});

    }

    void readRows() {
        for (size_t i = 0; i < rows.size(); ++i) {
            auto& stage = stages.at(i);
            stage.enabled = rows[i].FindName(L"Power").as<Primitives::ToggleButton>().IsChecked().Value();
            for (auto& [box, field] : controls[i]) {
                double v = box.Value();
                if (!std::isfinite(v)) throw hresult_invalid_argument();
                stage.params.*(field->value) = v;
            }
        }
    }

    void addFields(FrameworkElement row, Stage const& s) {
        auto panel = row.FindName(L"Params").as<StackPanel>();
        Grid grid{nullptr};
        int index = 0;
        for (const auto& f : vstmic::fields) {
            if (f.kind != s.kind) continue;
            int col = index++ % 3;
            if (col == 0) {
                grid = Grid();
                grid.ColumnSpacing(12);
                for (int j = 0; j < 3; ++j) grid.ColumnDefinitions().Append(ColumnDefinition());
                panel.Children().Append(grid);
            }
            NumberBox box;
            box.FontFamily(Media::FontFamily(L"Bahnschrift"));
            box.Name(f.key);
            box.Header(box_value(hstring(f.label)));
            box.Minimum(f.low);
            box.Maximum(f.high);
            box.SmallChange(f.step);
            box.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Hidden);
            box.Value(s.params.*(f.value));
            Grid::SetColumn(box, col);
            controls.back().emplace_back(box, &f);
            box.ValueChanged([this](auto&&, auto&&){ view.needsCheck = true; });
            grid.Children().Append(box);
        }
    }

    std::vector<MenuFlyoutItem> editors;
    std::vector<bool> editorEnabled;
    std::optional<Media::SolidColorBrush> hoverBorder, normalBorder, hoverBg, normalBg, lightOn, lightOff;
    void ensureBrushes() {
        if (hoverBorder) return;
        hoverBorder.emplace(winrt::Windows::UI::Color{255,201,112,54});
        normalBorder.emplace(winrt::Windows::UI::Color{255,52,53,56});
        hoverBg.emplace(winrt::Windows::UI::Color{255,52,42,36});
        normalBg.emplace(winrt::Windows::UI::Color{255,37,38,41});
        lightOn.emplace(winrt::Windows::UI::Color{255,255,145,72});
        lightOff.emplace(winrt::Windows::UI::Color{255,109,110,115});
    }
    Flyout picker{nullptr};
    void showPicker() {
        discover();
        picker = Flyout();
        StackPanel body;
        body.Width(310);
        body.Spacing(8);
        body.RequestedTheme(ElementTheme::Dark);
        TextBox search;
        search.PlaceholderText(L"Search effects");
        body.Children().Append(search);
        ScrollViewer scroll;
        scroll.MaxHeight(290);
        StackPanel results;
        scroll.Content(results);
        body.Children().Append(scroll);
        auto filter = [this, results](hstring const& query) {
            results.Children().Clear();
            for (size_t j = 0; j < catalog.size(); ++j) {
                auto& item = catalog[j];
                auto label = title(item);
                if (!query.empty() && FindStringOrdinal(FIND_FROMSTART, label.c_str(), -1,
                                                        query.c_str(), -1, TRUE) < 0) continue;
                Button choice;
                choice.HorizontalAlignment(HorizontalAlignment::Stretch);
                choice.HorizontalContentAlignment(HorizontalAlignment::Left);
                choice.Content(box_value(hstring(label + (item.path.empty() ? L"   ·   Built-in" : L"   ·   VST3"))));
                if (!item.path.empty()) ToolTipService::SetToolTip(choice, box_value(hstring(item.path)));
                choice.Click([this, j](auto&&, auto&&) {
                    picker.Hide();
                    appendEffect(j);
                });
                results.Children().Append(choice);
            }
            if (!results.Children().Size()) {
                TextBlock empty;
                empty.Text(L"No matching effects");
                results.Children().Append(empty);
            }
        };
        filter(L"");
        Button rescan;
        rescan.Content(box_value(L"Rescan plugins"));
        rescan.Click([this, filter, search](auto&&, auto&&) {
            discover();
            filter(search.Text());
        });
        body.Children().Append(rescan);
        search.TextChanged([filter](auto const& sender, auto&&) {
            filter(sender.template as<TextBox>().Text());
        });
        Button browse;
        browse.Content(box_value(L"Browse for VST3…"));
        browse.Click([this](auto&&, auto&&) {
            picker.Hide();
            appendEffect(0, true);
        });
        body.Children().Append(browse);
        picker.Content(body);
        picker.ShowAt(view.get<Button>(L"Add"));
    }

    void relocate(size_t from, size_t to) {
        if (from == to || from >= stages.size() || to > stages.size()) return;
        try {
            readRows();
            auto item = std::move(stages[from]);
            auto live = liveIndex[from];
            stages.erase(stages.begin()+from);
            liveIndex.erase(liveIndex.begin()+from);
            if (to <= stages.size()) {
                stages.insert(stages.begin()+to, std::move(item));
                liveIndex.insert(liveIndex.begin()+to, live);
            }
            rebuild();
        } catch (...) { view.notifyError(L"Check the effect values."); }
    }

    static constexpr size_t none = SIZE_MAX;
    size_t dragging = none, target = none;
    float pointerY = 0;
    double grabOffset = 0;
    std::vector<Media::TranslateTransform> offsets;
    uint32_t dragPointer = 0;
    void mark(size_t index, bool on) {
        if (index >= rows.size()) return;
        ensureBrushes();
        auto panel = rows[index].as<StackPanel>();
        panel.BorderBrush(on ? *hoverBorder : *normalBorder);
        panel.Background(on ? *hoverBg : *normalBg);
    }
    void track(bool scroll) {
        if (dragging == none) return;
        auto viewport = view.get<ScrollViewer>(L"Scroller");
        if (scroll) {
            auto top = viewport.TransformToVisual(view.root).TransformPoint({0,0}).Y;
            auto delta = pointerY < top + 32 ? -24 : pointerY > top + viewport.ActualHeight() - 32 ? 24 : 0;
            if (delta) viewport.ChangeView(nullptr, viewport.VerticalOffset() + delta, nullptr, true);
        }
        // Use the unshifted layout for hit testing, so sliding a sibling into
        // the gap never changes the drop target under a stationary pointer.
        auto list = view.get<StackPanel>(L"Rows");
        double top = list.TransformToVisual(view.root).TransformPoint({0,0}).Y;
        double height = rows[dragging].ActualHeight();
        double shift = height + list.Spacing();
        double y = top;
        double original = top;
        size_t dest = dragging;
        for (size_t j = 0; j < rows.size(); ++j) {
            double h = rows[j].ActualHeight();
            if (j == dragging) original = y;
            if (j < dragging && pointerY <= y + h/2) dest = std::min(dest, j);
            if (j > dragging && pointerY >= y + h/2) dest = j;
            y += h + list.Spacing();
        }
        double bottom = std::max(top, y - list.Spacing() - height);
        offsets[dragging].Y(std::clamp(pointerY - grabOffset, top, bottom) - original);
        if (target == dest) return;
        target = dest;
        for (size_t j = 0; j < rows.size(); ++j) {
            if (j == dragging) continue;
            bool before = j >= dest && j < dragging;
            bool after = j > dragging && j <= dest;
            offsets[j].Y(before ? shift : after ? -shift : 0);
        }
    }
    void endDrag(bool drop) {
        if (dragging == none) return;
        auto from = dragging, to = target;
        dragging = target = none;
        for (auto& offset : offsets) offset.Y(0);
        Canvas::SetZIndex(rows[from], 0);
        mark(from, false);
        if (drop) relocate(from, to);
    }
    void wireGrip(Grid const& grip, size_t i) {
        using Input::PointerRoutedEventArgs;
        grip.PointerPressed([this, i](auto const& sender, PointerRoutedEventArgs const& e) {
            auto pt = e.GetCurrentPoint(view.root);
            if (dragging != none || !pt.Properties().IsLeftButtonPressed()) return;
            if (!sender.template as<Grid>().CapturePointer(e.Pointer())) return;
            dragPointer = e.Pointer().PointerId();
            pointerY = pt.Position().Y;
            grabOffset = e.GetCurrentPoint(rows[i]).Position().Y;
            dragging = i;
            Canvas::SetZIndex(rows[i], 10);
            mark(i, true);
            track(false);
            e.Handled(true);
        });
        grip.PointerMoved([this, i](auto&&, PointerRoutedEventArgs const& e) {
            if (dragging != i || dragPointer != e.Pointer().PointerId()) return;
            pointerY = e.GetCurrentPoint(view.root).Position().Y;
            track(false);
            e.Handled(true);
        });
        grip.PointerReleased([this, i](auto&&, PointerRoutedEventArgs const& e) {
            if (dragging != i || dragPointer != e.Pointer().PointerId()) return;
            pointerY = e.GetCurrentPoint(view.root).Position().Y;
            track(false);
            e.Handled(true);
            endDrag(true);
        });
        grip.PointerCaptureLost([this, i](auto&&, auto&&) { if (dragging == i) endDrag(false); });
        grip.PointerCanceled([this, i](auto&&, auto&&) { if (dragging == i) endDrag(false); });
    }

    std::function<void(size_t, const std::wstring&)> onResetPlugin;
    void resetBuiltin(size_t i) {
        if (i >= stages.size() || stages[i].kind == L"vst3") return;
        stages[i].params = {};
        for (auto& [box, field] : controls.at(i))
            box.Value(stages[i].params.*(field->value));
        view.needsCheck = true;
    }
    void rebuild() {
        endDrag(false);
        ensureBrushes();
        editors.clear();
        editorEnabled.clear();
        view.needsCheck = true;
        auto list = view.get<StackPanel>(L"Rows");
        list.Children().Clear();
        rows.clear();
        meters.clear();
        offsets.clear();
        controls.clear();
        for (size_t i = 0; i < stages.size(); ++i) {
            auto& s = stages[i];
            auto row = Markup::XamlReader::Load(rowLayout).as<FrameworkElement>();
            rows.push_back(row);
            meters.emplace_back(row);
            offsets.emplace_back();
            row.RenderTransform(offsets.back());
            controls.emplace_back();
            auto caption = title(s);
            auto name = row.FindName(L"Title").as<TextBlock>();
            name.Text(caption);
            wireGrip(row.FindName(L"Grip").as<Grid>(), i);
            auto power = row.FindName(L"Power").as<Primitives::ToggleButton>();
            auto light = row.FindName(L"Light").as<Border>();
            power.IsChecked(s.enabled);
            auto paint = [this, light, name](bool enabled) {
                light.Background(enabled ? *lightOn : *lightOff);
                name.Opacity(enabled ? 1 : .55);
            };
            paint(s.enabled);
            auto changed = [this, paint](auto const& sender, auto&&) {
                paint(sender.template as<Primitives::ToggleButton>().IsChecked().Value());
                view.needsCheck = true;
            };
            power.Checked(changed);
            power.Unchecked(changed);
            row.PointerEntered([this, i](auto&&, auto&&) { if (dragging == none) mark(i, true); });
            row.PointerExited([this, i](auto&&, auto&&) { if (dragging == none) mark(i, false); });
            ToolTipService::SetToolTip(power, box_value(L"Enable or bypass effect"));
            MenuFlyout menu;
            auto addItem = [&](const wchar_t* text) {
                MenuFlyoutItem option;
                option.Text(text);
                menu.Items().Append(option);
                return option;
            };
            auto edit = addItem(s.kind == L"vst3" ? L"Open plugin settings" : L"Adjust settings");
            editors.push_back(edit);
            editorEnabled.push_back(true);
            if (s.kind == L"vst3") {
                edit.Click([this, i](auto&&, auto&&) {
                    view.engine.openEditor(liveIndex.at(i));
                });
                std::error_code ec;
                ToolTipService::SetToolTip(name, box_value(hstring(s.path)));
                if (!std::filesystem::exists(s.path, ec)) {
                    name.Text(caption + L" · missing");
                    addItem(L"Locate missing plugin…").Click([this, i](auto&&, auto&&) {
                        locate(i);
                    });
                }
            } else {
                addFields(row, s);
                auto panel = row.FindName(L"Params").as<StackPanel>();
                auto titleArea = row.FindName(L"TitleArea").as<Grid>();
                auto toggle = [panel, edit]() {
                    bool open = panel.Visibility() != Visibility::Visible;
                    panel.Visibility(open ? Visibility::Visible : Visibility::Collapsed);
                    edit.Text(open ? L"Hide settings" : L"Adjust settings");
                };
                edit.Click([toggle](auto&&, auto&&) { toggle(); });
                titleArea.Tapped([toggle](auto&&, Input::TappedRoutedEventArgs const& e) {
                    toggle();
                    e.Handled(true);
                });
            }
            addItem(L"Reset to defaults").Click([this, i](auto&&, auto&&) {
                if (stages.at(i).kind == L"vst3") {
                    if (onResetPlugin) onResetPlugin(liveIndex.at(i), stages.at(i).id);
                } else resetBuiltin(i);
            });
            menu.Items().Append(MenuFlyoutSeparator());
            addItem(L"Remove").Click([this, i](auto&&, auto&&) { relocate(i, stages.size()); });
            row.FindName(L"More").as<Button>().Flyout(menu);
            list.Children().Append(row);
        }
        if (stages.empty()) {
            TextBlock hint;
            hint.Text(L"Empty chain · audio passes through unchanged");
            list.Children().Append(hint);
        }
    }
    static std::wstring browsePlugin() {
        wchar_t file[32768]{};
        OPENFILENAMEW dialog{sizeof(OPENFILENAMEW)};
        dialog.hwndOwner = GetActiveWindow();
        dialog.lpstrFile = file;
        dialog.nMaxFile = 32768;
        dialog.lpstrFilter = L"VST3 modules\0*.vst3\0\0";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
        return GetOpenFileNameW(&dialog) ? file : L"";
    }

    void locate(size_t i) {
        auto path = browsePlugin();
        if (path.empty()) return;
        if (_wcsicmp(std::filesystem::path(path).filename().c_str(),
                     std::filesystem::path(stages.at(i).path).filename().c_str())) {
            view.notifyError(L"Choose the same VST3 filename to preserve plugin settings.");
            return;
        }
        try {
            readRows();
            stages[i].path = path;
            liveIndex[i] = vstmic::EngineClient::slots;
            rebuild();
        } catch (...) { view.notifyError(L"Check effect values before locating the plugin."); }
    }

    void appendEffect(size_t choice, bool browse = false) {
        try {
            readRows();
            auto item = catalog.at(choice);
            if (browse) {
                auto file = browsePlugin();
                if (file.empty()) return;
                item = {L"vst3", file};
            }
            if (item.kind == L"vst3") item.id = vstmic::newGuidString();
            liveIndex.push_back(vstmic::EngineClient::slots);
            stages.push_back(std::move(item));
            rebuild();
            view.notifyError(L"");
        } catch (...) { view.notifyError(L"Could not add effect. Check your settings."); }
    }

    void refreshLevels() {
        for (size_t i = 0; i < rows.size(); ++i) {
            size_t index = liveIndex.at(i);
            bool current = index < vstmic::EngineClient::slots && index < liveEnabled.size();
            auto slot = view.engine.level(index);
            const wchar_t* reason = !current ? L"Pending" : !liveEnabled[index] ? L"Off" :
                !view.engine.active() ? (view.engine.starting() && stages[i].kind == L"vst3" ? L"Loading" : nullptr) :
                view.engine.bypassed() ? L"Bypassed" :
                slot.loading ? L"Loading" : slot.fault ? L"Fault" : nullptr;
            meters[i].update(slot.db, reason);
            if (stages[i].kind == L"vst3" && editorEnabled[i] != slot.editor) {
                editorEnabled[i] = slot.editor;
                editors.at(i).IsEnabled(slot.editor);
            }
        }
    }
};
}
