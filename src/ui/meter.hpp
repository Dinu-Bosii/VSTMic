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
}
