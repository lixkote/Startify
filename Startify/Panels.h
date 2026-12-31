#pragma once
#include "Model.h"

namespace st
{
    struct Options
    {
        std::wstring hover = L"Rainbow", colors = L"Rainbow";
        winrt::Windows::UI::Color accent{ 255, 0x4C, 0xC2, 0xFF };
        // system accent as it is, tiles are painted with this one
        winrt::Windows::UI::Color paint{ 255, 0, 0x78, 0xD7 };
        bool press = true, live = true, animations = true, visible = false;
        bool coloring = false, autoColor = true, subtle = false;
        double opacity = 1;     // of the automatic colors
        std::wstring tileColor = L"Accent", theme = L"Default";
        winrt::Windows::UI::Color custom{ 255, 0, 0x78, 0xD7 };
        bool round = true;
        bool Win10() const { return theme == L"Windows10"; }
        double Radius() const { return round ? 5 : 0; }
        int cells = 6;      // 8 with "more tiles"
        void Load();
    };
    inline Options g_options;

    // sizes of a theme. numbers for classic and w10 are measured on screenshots of the real ones
    struct Skin
    {
        const wchar_t* font = L"Segoe UI Variable Small";
        const wchar_t* barFont = L"Segoe UI Variable Text";
        const wchar_t* bigFont = L"Segoe UI Variable Display";
        // app list
        double text = 12, row = 36, header = 36, folder = 36, plate = 24;
        double listLeft = 12, listWidth = 261, tilesLeft = 276, right = 16;
        mux::Thickness headerText{ 12, 6, 0, 0 }, icon{ 4, 0, 0, 0 }, name{ 36, 2, 8, 0 }, childIcon{ 12, 0, 0, 0 }, childName{ 44, 2, 8, 0 }, chevron{ 0, 0, 6, 0 };
        // left bar
        double barButton = 48, barIcon = 48, barTop = 4;
        mux::Thickness barPlate{ 5, 5, 5, 5 };
        // groups
        double top = 17, groupGap = 12, groupRow = 32, title = 14;
        mux::Thickness groupHeader{ 0, -8, 0, 4 }, titleBox{ 2, 2, 52, 2 }, titlePadding{ 0, 5, 6, 6 }, caption{ 8, 0, 8, 6 };
        bool overlay = true;
    };
    inline Skin g_skin;

    std::optional<winrt::Windows::UI::Color> ParseColor(std::wstring_view s);
    std::wstring ColorText(winrt::Windows::UI::Color c);
    // color of a tile, empty when its a plain one
    std::optional<winrt::Windows::UI::Color> PaintOf(Tile const& t);
    // "10" version of a style in the w10 theme
    mux::Style ThemeStyle(std::wstring name);
    void DressMenu(muxc::MenuFlyout const& m);
    // color picker with ready ones on top. buttons go at the bottom and close it
    using PickerButtons = std::vector<std::pair<winrt::hstring, std::function<void()>>>;
    void PickColor(mux::FrameworkElement const& at, winrt::Windows::UI::Color now, std::function<void(winrt::Windows::UI::Color)> changed, std::function<void()> closed, PickerButtons const& buttons = {});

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
        static constexpr double ColumnGap = 16;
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
