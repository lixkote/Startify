#include "pch.h"
#include "Core.h"
#include "Panels.h"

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
            heights[i % columns] += c.DesiredSize().Height + RowGap;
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
            heights[col] += h + RowGap;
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
