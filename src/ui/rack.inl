using Stage = vstmic::Stage;
    using Params = vstmic::Settings;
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
    std::vector<Endpoint> inputs, outputs;
    std::vector<FrameworkElement> rows;
    struct Field {
        wchar_t const* key;
        wchar_t const* label;
        double low, high, step;
        double Params::* value;
    };
    std::vector<std::vector<std::pair<NumberBox, const Field*>>> controls;
    static constexpr Field fields[]{
        {L"highPassHz", L"Cutoff (Hz)", 0, 500, 5, &Params::highPassHz},
        {L"shelfHz", L"Shelf (Hz)", 1000, 20000, 250, &Params::shelfHz},
        {L"shelfDb", L"Shelf gain (dB)", -18, 0, 1, &Params::shelfDb},
        {L"thresholdDb", L"Threshold (dB)", -60, 0, 1, &Params::thresholdDb},
        {L"ratio", L"Ratio", 1, 20, 0.5, &Params::ratio},
        {L"makeupDb", L"Makeup (dB)", -24, 18, 1, &Params::makeupDb},
        {L"attackMs", L"Attack (ms)", 0.1, 200, 1, &Params::attackMs},
        {L"releaseMs", L"Release (ms)", 5, 2000, 5, &Params::releaseMs},
    };
    static std::wstring title(Stage const& s) {
        if (s.kind == L"highpass") return L"High-pass filter";
        if (s.kind == L"shelf") return L"High shelf";
        if (s.kind == L"compressor") return L"Compressor";
        return std::filesystem::path(s.path).stem().wstring();
    }

    static void populate(ComboBox box, std::vector<Endpoint>& devices, const std::wstring& chosen) {
        box.Items().Clear();
        int selected = -1;
        for (auto& e : devices) {
            if (e.id == chosen || e.name == chosen) selected = int(box.Items().Size());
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
        populate(get<ComboBox>(L"MicDevice"), inputs, source);
        populate(get<ComboBox>(L"CableDevice"), outputs, destination);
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
        int first = s.kind == L"highpass" ? 0 : s.kind == L"shelf" ? 1 : 3;
        int end = first == 0 ? 1 : first == 1 ? 3 : 8;
        Grid grid{nullptr};
        for (int i = first; i < end; ++i) {
            int col = (i-first)%3;
            if (col == 0) {
                grid = Grid();
                grid.ColumnSpacing(12);
                for (int j = 0; j < 3; ++j) grid.ColumnDefinitions().Append(ColumnDefinition());
                panel.Children().Append(grid);
            }
            auto& f = fields[i];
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
            box.ValueChanged([this](auto&&, auto&&){ needsCheck = true; });
            grid.Children().Append(box);
        }
    }

    std::vector<MenuFlyoutItem> editors;
    Flyout picker{nullptr};
    size_t addAt = 0;
    void showPicker(size_t position) {
        discover();
        addAt = position;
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
                    insert(j, addAt);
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
        search.TextChanged([filter](auto const& sender, auto&&) {
            filter(sender.template as<TextBox>().Text());
        });
        Button browse;
        browse.Content(box_value(L"Browse for VST3…"));
        browse.Click([this](auto&&, auto&&) {
            picker.Hide();
            insert(0, addAt, true);
        });
        body.Children().Append(browse);
        picker.Content(body);
        picker.ShowAt(position < rows.size() ? rows[position].FindName(L"More").as<Button>() : get<Button>(L"Add"));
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
        } catch (...) { notifyError(L"Check the effect values."); }
    }

    static constexpr size_t none = SIZE_MAX;
    size_t dragging = none, target = none;
    float pointerY = 0;
    double grabOffset = 0;
    std::vector<Media::TranslateTransform> offsets;
    uint32_t dragPointer = 0;
    void mark(size_t index, bool on) {
        if (index >= rows.size()) return;
        auto panel = rows[index].as<StackPanel>();
        panel.BorderBrush(Media::SolidColorBrush(on ? winrt::Windows::UI::Color{255,201,112,54}
                                                    : winrt::Windows::UI::Color{255,52,53,56}));
        panel.Background(Media::SolidColorBrush(on ? winrt::Windows::UI::Color{255,52,42,36}
                                                  : winrt::Windows::UI::Color{255,37,38,41}));
    }
    void track(bool scroll) {
        if (dragging == none) return;
        auto viewport = get<ScrollViewer>(L"Scroller");
        if (scroll) {
            auto top = viewport.TransformToVisual(root).TransformPoint({0,0}).Y;
            auto delta = pointerY < top + 32 ? -24 : pointerY > top + viewport.ActualHeight() - 32 ? 24 : 0;
            if (delta) viewport.ChangeView(nullptr, viewport.VerticalOffset() + delta, nullptr, true);
        }
        // Use the unshifted layout for hit testing, so sliding a sibling into
        // the gap never changes the drop target under a stationary pointer.
        auto list = get<StackPanel>(L"Rows");
        double top = list.TransformToVisual(root).TransformPoint({0,0}).Y;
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
            auto pt = e.GetCurrentPoint(root);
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
            pointerY = e.GetCurrentPoint(root).Position().Y;
            track(false);
            e.Handled(true);
        });
        grip.PointerReleased([this, i](auto&&, PointerRoutedEventArgs const& e) {
            if (dragging != i || dragPointer != e.Pointer().PointerId()) return;
            pointerY = e.GetCurrentPoint(root).Position().Y;
            track(false);
            e.Handled(true);
            endDrag(true);
        });
        grip.PointerCaptureLost([this, i](auto&&, auto&&) { if (dragging == i) endDrag(false); });
        grip.PointerCanceled([this, i](auto&&, auto&&) { if (dragging == i) endDrag(false); });
    }

    void rebuild() {
        endDrag(false);
        editors.clear();
        needsCheck = true;
        auto list = get<StackPanel>(L"Rows");
        list.Children().Clear();
        rows.clear();
        offsets.clear();
        controls.clear();
        for (size_t i = 0; i < stages.size(); ++i) {
            auto& s = stages[i];
            auto row = Markup::XamlReader::Load(rowLayout).as<FrameworkElement>();
            rows.push_back(row);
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
            auto paint = [light, name](bool enabled) {
                light.Background(Media::SolidColorBrush(enabled ? winrt::Windows::UI::Color{255,255,145,72}
                                                               : winrt::Windows::UI::Color{255,109,110,115}));
                name.Opacity(enabled ? 1 : .55);
            };
            paint(s.enabled);
            auto changed = [this, paint](auto const& sender, auto&&) {
                paint(sender.template as<Primitives::ToggleButton>().IsChecked().Value());
                needsCheck = true;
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
            if (s.kind == L"vst3") {
                edit.Click([this, i](auto&&, auto&&) {
                    auto index = liveIndex.at(i);
                    if (index >= vstmic::State::slots || !control || !control->state->active) return;
                    auto hwnd = static_cast<HWND>(LongToHandle(control->state->stage[index].editor));
                    DWORD pid = 0;
                    if (GetWindowThreadProcessId(hwnd, &pid)) {
                        AllowSetForegroundWindow(pid);
                        PostMessageW(hwnd, WM_APP + 37, 0, 0);
                    }
                });
                std::error_code ec;
                ToolTipService::SetToolTip(name, box_value(hstring(s.path)));
                if (!std::filesystem::exists(s.path, ec)) name.Text(caption + L" · missing");
            } else {
                addFields(row, s);
                auto panel = row.FindName(L"Params").as<StackPanel>();
                edit.Click([panel](auto&&, auto&&) {
                    panel.Visibility(panel.Visibility() == Visibility::Visible ? Visibility::Collapsed : Visibility::Visible);
                });
            }
            addItem(L"Insert before…").Click([this, i](auto&&, auto&&) { showPicker(i); });
            menu.Items().Append(MenuFlyoutSeparator());
            addItem(L"Remove effect").Click([this, i](auto&&, auto&&) { relocate(i, stages.size()); });
            row.FindName(L"More").as<Button>().Flyout(menu);
            list.Children().Append(row);
        }
        if (stages.empty()) {
            TextBlock hint;
            hint.Text(L"Empty chain · audio passes through unchanged");
            list.Children().Append(hint);
        }
    }
