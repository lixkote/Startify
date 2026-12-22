#pragma once
#include "Model.h"

namespace st
{
    struct Options
    {
        std::wstring hover = L"Rainbow", colors = L"Rainbow";
        winrt::Windows::UI::Color accent{ 255, 0x4C, 0xC2, 0xFF };
        bool press = true, live = true, animations = true, visible = false;
        int cells = 6;      // 8 with "more tiles"
        void Load();
    };
    inline Options g_options;

    // tiles inside one group
    struct TilePanel : muxc::PanelT<TilePanel>
    {
        std::shared_ptr<TileGroup> group;
        wf::Size MeasureOverride(wf::Size const& available);
        wf::Size ArrangeOverride(wf::Size const& final);
        // makes room at "to", the dragged one keeps its old slot
        void Preview(int from, int to);
        // index in the list as if "skip" was already taken out
        int IndexAt(wf::Point p, int skip);

    private:
        int dragged = -1, insertAt = -1;
        std::vector<wf::Rect> Slots(std::vector<int> const& order, int& rows);
    };

    // groups next to each other
    struct GroupsPanel : muxc::PanelT<GroupsPanel>
    {
        int columns = 1;
        static constexpr double ColumnGap = 16, RowGap = 12;
        static double WidthFor(int columns) { return columns * GroupWidth(g_options.cells) + (columns - 1) * ColumnGap; }
        wf::Size MeasureOverride(wf::Size const& available);
        wf::Size ArrangeOverride(wf::Size const& final);
        // same idea as in TilePanel, the dragged one keeps its old place
        void Preview(int from, int to);
        // where it should go when its corner is moved this far
        int IndexFor(int from, double dx, double dy);

    private:
        int dragged = -1, insertAt = -1;
        std::vector<wf::Rect> Slots(std::vector<int> const& order);
        std::vector<int> Order(int from, int to);
    };
}
