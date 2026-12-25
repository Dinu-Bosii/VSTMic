#pragma once
#include "view.hpp"

namespace {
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
    Media::SolidColorBrush normal{winrt::Windows::UI::Color{255,195,196,201}};
    bool routing;
    int held = 0;
    ULONGLONG until = 0;
    int lit = 0;
    LONG lastDb = -96;
    std::wstring lastReason;
    bool reasonSet = false;

    // The first 12 segments cover 5 dB each. Above -36 dBFS each segment covers 1 dB.
    static constexpr int boundary(LONG db) {
        return db <= -96 ? 0 : db < -36 ? (db + 100) / 5 : count + std::min<LONG>(db, 0);
    }

    void addScale() {
        Media::SolidColorBrush ink{winrt::Windows::UI::Color{255,176,180,185}};
        Media::FontFamily font(L"Bahnschrift");
        auto anchor = [&](FrameworkElement const& element, int index, int row) {
            Grid::SetRow(element, row);
            Grid::SetColumn(element, std::min(index, count - 1));
            element.HorizontalAlignment(index == count ? HorizontalAlignment::Right : HorizontalAlignment::Left);
            element.Width(1);
            track.Children().Append(element);
        };
        for (int i = 0; i <= count; i += 3) {
            Border tick;
            anchor(tick, i, 1);
            tick.VerticalAlignment(routing ? VerticalAlignment::Top : VerticalAlignment::Bottom);
            tick.Height(i % 6 ? 2 : 4);
            tick.Background(ink);
        }
        for (int db : {-96, -66, -36, -30, -24, -18, -12, -6, 0}) {
            const int i = boundary(db);
            Canvas origin;
            anchor(origin, i, routing ? 0 : 2);
            TextBlock label;
            label.SizeChanged([db, font](auto const& sender, SizeChangedEventArgs const& args) {
                double shift = 0;
                if (db < 0) {
                    TextBlock probe;
                    probe.FontFamily(font);
                    probe.FontSize(11);
                    probe.Text(L"-");
                    probe.Measure({100, 100});
                    shift = probe.DesiredSize().Width;
                }
                Canvas::SetLeft(sender.template as<TextBlock>(), (1.0 - args.NewSize().Width - shift) / 2);
            });
            label.FontFamily(font);
            label.FontSize(11);
            label.Foreground(ink);
            label.Text(std::to_wstring(db));
            origin.Children().Append(label);
            if (i % 12) {
                track.SizeChanged([label](auto const&, SizeChangedEventArgs const& args) {
                    label.Visibility(args.NewSize().Width < 252 ? Visibility::Collapsed : Visibility::Visible);
                });
            }
        }
    }

    explicit StageMeter(FrameworkElement const& row)
        : StageMeter(row.FindName(L"Meter").as<Grid>(), row.FindName(L"Level").as<TextBlock>(), false) {}

    StageMeter(Grid bar, TextBlock label, bool route = true)
        : track(bar), status(label), routing(route) {
        tip.Text(L"Silent");
        ToolTipService::SetToolTip(track, tip);
        cells.reserve(count);
        for (int i = 0; i < count; ++i) {
            track.ColumnDefinitions().Append(ColumnDefinition());
            auto& cell = cells.emplace_back();
            Grid::SetColumn(cell, i);
            if (routing) Grid::SetRow(cell, 2);
            cell.Background(idle);
            track.Children().Append(cell);
        }
        addScale();
    }

    void update(LONG db, const wchar_t* reason, ULONGLONG now = GetTickCount64()) {
        if (reason) db = -96;
        const int next = boundary(db);
        if (routing) {
            if (next >= held || now >= until) {
                if (held > lit) cells[held - 1].Background(idle);
                held = next;
                until = now + 800;
            }
            if (db == lastDb) return;
            status.Text(db <= -96 ? L"Silent" : std::to_wstring(db) + L" dB");
            status.Foreground(db >= 0 ? peak : normal);
        } else {
            const wchar_t* text = reason ? reason : L"";
            if (!reasonSet || lastReason != text) {
                lastReason = text;
                reasonSet = true;
                status.Text(text);
                track.Visibility(reason ? Visibility::Collapsed : Visibility::Visible);
            }
            if (db == lastDb) return;
        }
        lastDb = db;
        tip.Text(db <= -96 ? L"Silent" : std::to_wstring(db) + L" dBFS");

        while (lit > next) {
            if (lit != held) cells[lit - 1].Background(idle);
            --lit;
        }
        while (lit < next) {
            cells[lit].Background(lit >= count - 3 ? peak : lit >= count - 12 ? high : signal);
            ++lit;
        }
    }
};
}
