#include "pch.h"
#include "Core.h"
#include "Panels.h"
#include "Apps.h"
#include "Host.h"

using winrt::Windows::UI::Color;

namespace st
{
    void Options::Load()
    {
        auto& c = Config::Get();
        hover = c.Text(L"HoverEffect");
        colors = c.Text(L"RainbowColors");
        press = c.Flag(L"PressEffect");
        live = c.Flag(L"LiveTiles");
        animations = c.Flag(L"Animations");
        cells = c.Flag(L"MoreTiles") ? 8 : 6;
        theme = c.Text(L"Theme");
        round = c.Flag(L"RoundCorners");
        coloring = c.Flag(L"ColorTiles");
        autoColor = c.Flag(L"AutoColorTiles");
        tileColor = c.Text(L"TileColor");
        subtle = c.Flag(L"SubtleTileColors");
        opacity = 1 - std::clamp(c.Number(L"TileTransparency"), 0.0, 90.0) / 100;
        custom = ParseColor(c.Text(L"CustomTileColor")).value_or(Color{ 255, 0, 0x78, 0xD7 });

        Skin s;
        Cell = 52;
        s.overlay = theme != L"Flat" && theme != L"Classic" && !Win10();
        if (theme == L"Classic")
        {
            Cell = 50;
            s.font = L"Segoe UI Variable Text";
            s.text = 14;
            s.row = 40;
            s.header = s.folder = 48;
            s.listLeft = 5;
            s.listWidth = 245;
            s.tilesLeft = 278;
            s.right = 28;
            s.headerText = { 3, 0, 0, 8 };
            s.name = { 37, 0, 8, 0 };
            s.childIcon = { 22, 0, 0, 0 };
            s.childName = { 55, 0, 8, 0 };
            s.chevron = { 0, 0, 14, 0 };
            s.barButton = 44;
            s.barIcon = 46;
            s.barTop = 0;
            s.barPlate = { 6, 5, 8, 5 };
            s.top = 28;
            s.groupGap = 31;
            s.groupRow = 50;
            s.groupHeader = { 0, -1, 0, 15 };
            s.titleBox = { 6, 2, 52, 2 };
            s.caption = { 7, 0, 8, 5 };
        }
        else if (Win10())
        {
            s.font = s.barFont = s.bigFont = L"Segoe UI";
            s.plate = 32;
            s.listLeft = 10;
            s.listWidth = 249;
            s.tilesLeft = 262;
            s.headerText = { 3, 6, 0, 0 };
            s.name = { 43, 0, 8, 0 };
            s.childName = { 51, 0, 8, 0 };
            s.barIcon = 44;
            s.barPlate = {};
            s.groupGap = 24;
            s.title = 12;
            s.groupHeader = { 0, -6, 0, 2 };
            s.titlePadding = { 0, 7, 6, 6 };
        }
        g_skin = s;
    }

    std::optional<Color> ParseColor(std::wstring_view s)
    {
        if ((s.size() != 7 && s.size() != 9) || s[0] != L'#') return {};
        unsigned c = wcstoul(std::wstring(s.substr(1)).c_str(), nullptr, 16);
        return Color{ s.size() == 9 ? (BYTE)(c >> 24) : (BYTE)255, (BYTE)(c >> 16), (BYTE)(c >> 8), (BYTE)c };
    }

    std::wstring ColorText(Color c)
    {
        wchar_t s[10];
        if (c.A == 255) swprintf_s(s, L"#%02X%02X%02X", c.R, c.G, c.B);
        else swprintf_s(s, L"#%02X%02X%02X%02X", c.A, c.R, c.G, c.B);
        return s;
    }

    std::optional<Color> PaintOf(Tile const& t)
    {
        if (!g_options.coloring || !t.gif.empty() || t.background == L"none") return {};
        if (auto own = ParseColor(t.background)) return own;
        if (!g_options.autoColor) return {};
        Color c = g_options.paint;
        if (Same(g_options.tileColor, L"Custom")) c = g_options.custom;
        else if (Same(g_options.tileColor, L"Blue")) c = { 255, 0, 0x78, 0xD7 };
        else if (Same(g_options.tileColor, L"Icon")) c = IconColor(t.aumid.empty() ? t.path : L"shell:AppsFolder\\" + t.aumid);
        if (g_options.subtle)
        {
            // halfway to gray, and a bit darker so it doesnt shine
            double gray = c.R * 0.299 + c.G * 0.587 + c.B * 0.114;
            auto calm = [&](BYTE v) { return (BYTE)std::lround((v + gray) / 2 * 0.85); };
            c = { c.A, calm(c.R), calm(c.G), calm(c.B) };
        }
        c.A = (BYTE)std::lround(c.A * g_options.opacity);
        return c;
    }

    // ---- menus and the color picker

    mux::Style ThemeStyle(std::wstring name)
    {
        if (g_options.Win10()) name += L"10";
        return mux::Application::Current().Resources().Lookup(winrt::box_value(winrt::hstring(name))).as<mux::Style>();
    }

    static mux::Style PresenterStyle(winrt::Windows::UI::Xaml::Interop::TypeName const& type)
    {
        mux::Style s(type);
        // a painted tile has its own theme, its menu would take it too
        s.Setters().Append(mux::Setter(mux::FrameworkElement::RequestedThemeProperty(), winrt::box_value(FlyoutAcrylic::light ? mux::ElementTheme::Light : mux::ElementTheme::Dark)));
        if (!g_options.round) s.Setters().Append(mux::Setter(muxc::Control::CornerRadiusProperty(), winrt::box_value(mux::CornerRadius{})));
        return s;
    }

    static void DressItems(wf::Collections::IVector<muxc::MenuFlyoutItemBase> const& items)
    {
        for (auto const& i : items)
        {
            if (g_options.round) i.ClearValue(muxc::Control::CornerRadiusProperty());
            else i.CornerRadius({});
            auto sub = i.try_as<muxc::MenuFlyoutSubItem>();
            if (g_options.Win10())
            {
                i.FontFamily(muxm::FontFamily(L"Segoe UI"));
                i.Style(ThemeStyle(sub ? L"MenuSub" : i.try_as<muxc::ToggleMenuFlyoutItem>() ? L"MenuToggle" : L"MenuItem"));
            }
            else
            {
                i.ClearValue(muxc::Control::FontFamilyProperty());
                i.ClearValue(mux::FrameworkElement::StyleProperty());
            }
            if (sub) DressItems(sub.Items());
        }
    }

    void DressMenu(muxc::MenuFlyout const& m)
    {
        m.MenuFlyoutPresenterStyle(PresenterStyle(winrt::xaml_typename<muxc::MenuFlyoutPresenter>()));
        DressItems(m.Items());
    }

    void PickColor(mux::FrameworkElement const& at, Color now, std::function<void(Color)> changed, std::function<void()> closed, PickerButtons const& buttons)
    {
        double r = g_options.round ? 4 : 0;
        muxc::ColorPicker p;
        p.Color(now);
        p.IsAlphaEnabled(true);
        p.IsAlphaTextInputVisible(false);
        p.IsColorPreviewVisible(false);
        p.IsColorChannelTextInputVisible(false);
        p.IsMoreButtonVisible(false);
        p.HorizontalAlignment(mux::HorizontalAlignment::Center);
        p.ColorChanged([changed](auto&&, muxc::ColorChangedEventArgs const& e) { changed(e.NewColor()); });

        // the ones w10 has in personalization
        muxc::VariableSizedWrapGrid ready;
        ready.Orientation(muxc::Orientation::Horizontal);
        ready.MaximumRowsOrColumns(8);
        ready.ItemWidth(33);
        ready.ItemHeight(33);
        ready.HorizontalAlignment(mux::HorizontalAlignment::Center);
        for (auto text : { L"#0078D7", L"#0063B1", L"#2D7D9A", L"#0099BC", L"#018574", L"#00B294", L"#107C10", L"#498205",
            L"#FFB900", L"#F7630C", L"#DA3B01", L"#E81123", L"#C30052", L"#881798", L"#744DA9", L"#4A5459" })
        {
            Color c = *ParseColor(text);
            muxc::Border fill;
            fill.Background(muxm::SolidColorBrush(c));
            fill.CornerRadius({ r / 2, r / 2, r / 2, r / 2 });
            muxc::Button b;
            b.Width(31);
            b.Height(31);
            b.Padding({ 2, 2, 2, 2 });
            b.CornerRadius({ r, r, r, r });
            b.HorizontalContentAlignment(mux::HorizontalAlignment::Stretch);
            b.VerticalContentAlignment(mux::VerticalAlignment::Stretch);
            b.Content(fill);
            mux::Automation::AutomationProperties::SetName(b, text);
            // transparency stays how it was set
            b.Click([p, c](auto&&, auto&&) { p.Color({ p.Color().A, c.R, c.G, c.B }); });
            ready.Children().Append(b);
        }

        muxc::Flyout f;
        muxc::StackPanel box;
        box.Spacing(12);
        box.Children().Append(ready);
        box.Children().Append(p);
        muxc::Grid row;
        row.ColumnSpacing(8);
        for (int i = 0; i < (int)buttons.size(); i++)
        {
            row.ColumnDefinitions().Append(muxc::ColumnDefinition());
            muxc::Button b;
            b.Content(winrt::box_value(buttons[i].first));
            b.HorizontalAlignment(mux::HorizontalAlignment::Stretch);
            b.CornerRadius({ r, r, r, r });
            b.Click([f, what = buttons[i].second](auto&&, auto&&) { what(); f.Hide(); });
            muxc::Grid::SetColumn(b, i);
            row.Children().Append(b);
        }
        if (!buttons.empty()) box.Children().Append(row);
        f.Content(box);
        f.SystemBackdrop(FlyoutBackdrop());
        f.FlyoutPresenterStyle(PresenterStyle(winrt::xaml_typename<muxc::FlyoutPresenter>()));
        // our window is cut to the menu, this has to live outside of it
        f.ShouldConstrainToRootBounds(false);
        f.Placement(muxc::Primitives::FlyoutPlacementMode::Right);
        f.Closed([closed](auto&&, auto&&) { closed(); });
        // same as with uninstall, the menu before it has to go first
        at.DispatcherQueue().TryEnqueue(winrt::Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [f, at] { if (at.IsLoaded()) f.ShowAt(at); });
    }

    static std::vector<int> Range(int n)
    {
        std::vector<int> r(n);
        for (int i = 0; i < n; i++) r[i] = i;
        return r;
    }

    std::vector<wf::Rect> TilePanel::Slots(std::vector<int> const& order, int& rows)
    {
        std::vector<TileSize> sizes;
        for (int i : order) sizes.push_back(group->tiles[i]->size);
        auto slots = ArrangeTiles(sizes, g_options.cells, rows);
        std::vector<wf::Rect> rects(order.size());
        for (size_t i = 0; i < order.size(); i++)
            rects[order[i]] = { (float)(slots[i].x * Cell), (float)(slots[i].y * Cell), (float)(slots[i].w * Cell - Gap), (float)(slots[i].h * Cell - Gap) };
        return rects;
    }

    wf::Size TilePanel::MeasureOverride(wf::Size const&)
    {
        int n = (int)Children().Size(), rows = 0;
        if (group && n == (int)group->tiles.size())
        {
            auto rects = Slots(Range(n), rows);
            for (int i = 0; i < n; i++) Children().GetAt(i).Measure({ rects[i].Width, rects[i].Height });
        }
        return { (float)GroupWidth(g_options.cells), (float)std::max(0.0, rows * Cell - Gap) };
    }

    wf::Size TilePanel::ArrangeOverride(wf::Size const& final)
    {
        int n = (int)Children().Size(), rows = 0;
        if (!group || n != (int)group->tiles.size()) return final;
        auto rects = Slots(Range(n), rows);
        if (dragged >= 0 && dragged < n)
        {
            auto order = Range(n);
            order.erase(order.begin() + dragged);
            order.insert(order.begin() + std::clamp(insertAt, 0, (int)order.size()), dragged);
            auto home = rects[dragged];
            rects = Slots(order, rows);
            rects[dragged] = home;
        }
        for (int i = 0; i < n; i++) Children().GetAt(i).Arrange(rects[i]);
        return final;
    }

    void TilePanel::Preview(int from, int to)
    {
        if (dragged == from && insertAt == to) return;
        dragged = from;
        insertAt = to;
        InvalidateArrange();
    }

    int TilePanel::IndexAt(wf::Point p, int skip)
    {
        if (!group) return 0;
        int rows, at = 0, n = (int)group->tiles.size();
        auto rects = Slots(Range(n), rows);
        for (int i = 0; i < n; i++)
        {
            if (i == skip) continue;
            auto& r = rects[i];
            if (p.Y < r.Y + r.Height + Gap && p.X < r.X + r.Width + Gap)
            {
                if (p.Y < r.Y) return at;
                if (p.X >= r.X) return p.X < r.X + r.Width / 2 ? at : at + 1;
            }
            at++;
        }
        return at;
    }

    wf::Size GroupsPanel::MeasureOverride(wf::Size const&)
    {
        std::vector<double> heights(columns);
        double w = GroupWidth(g_options.cells);
        for (uint32_t i = 0; i < Children().Size(); i++)
        {
            auto c = Children().GetAt(i);
            c.Measure({ (float)w, std::numeric_limits<float>::infinity() });
            heights[i % columns] += c.DesiredSize().Height + g_skin.groupGap;
        }
        return { (float)WidthFor(columns), (float)*std::max_element(heights.begin(), heights.end()) };
    }

    std::vector<wf::Rect> GroupsPanel::Slots(std::vector<int> const& order)
    {
        std::vector<wf::Rect> r(order.size());
        std::vector<double> heights(columns);
        double w = GroupWidth(g_options.cells);
        for (size_t i = 0; i < order.size(); i++)
        {
            int col = (int)i % columns;
            float h = Children().GetAt(order[i]).DesiredSize().Height;
            r[order[i]] = { (float)(col * (w + ColumnGap)), (float)heights[col], (float)w, h };
            heights[col] += h + g_skin.groupGap;
        }
        return r;
    }

    std::vector<int> GroupsPanel::Order(int from, int to)
    {
        std::vector<int> o;
        int n = (int)Children().Size();
        for (int i = 0; i < n; i++) if (i != from || to < 0) o.push_back(i);
        if (from >= 0 && from < n && to >= 0) o.insert(o.begin() + std::min(to, (int)o.size()), from);
        return o;
    }

    wf::Size GroupsPanel::ArrangeOverride(wf::Size const& final)
    {
        auto rects = Slots(Order(dragged, insertAt));
        if (dragged >= 0 && dragged < (int)rects.size()) rects[dragged] = Slots(Order(-1, -1))[dragged];
        for (uint32_t i = 0; i < Children().Size(); i++) Children().GetAt(i).Arrange(rects[i]);
        return final;
    }

    void GroupsPanel::Preview(int from, int to)
    {
        if (from == dragged && to == insertAt) return;
        dragged = from;
        insertAt = to;
        InvalidateArrange();
    }

    int GroupsPanel::IndexFor(int from, double dx, double dy)
    {
        int n = (int)Children().Size(), best = from;
        if (from < 0 || from >= n) return from;
        auto home = Slots(Order(-1, -1))[from];
        double nearest = 1e18;
        for (int to = 0; to < n; to++)
        {
            auto r = Slots(Order(from, to))[from];
            double x = home.X + dx - r.X, y = home.Y + dy - r.Y, d = x * x + y * y;
            if (d < nearest) { nearest = d; best = to; }
        }
        return best;
    }
}
