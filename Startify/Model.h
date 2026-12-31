#pragma once

namespace st
{
    enum class TileSize { Small, Medium, Wide, Large };

    inline double Cell = 52;        // small tile + gap, themes change it
    constexpr double Gap = 4;

    inline int Columns(TileSize s) { return s == TileSize::Small ? 1 : s == TileSize::Medium ? 2 : 4; }
    inline int Rows(TileSize s) { return s == TileSize::Small ? 1 : s == TileSize::Large ? 4 : 2; }
    inline double WidthOf(TileSize s) { return Columns(s) * Cell - Gap; }
    inline double HeightOf(TileSize s) { return Rows(s) * Cell - Gap; }
    inline double GroupWidth(int cells) { return cells * Cell - Gap; }

    struct Slot { int x = 0, y = 0, w = 0, h = 0; };
    std::vector<Slot> ArrangeTiles(std::vector<TileSize> const& sizes, int cells, int& rows);

    // live tile content, one notification already split per tile size
    struct TileNode
    {
        enum Kind { Text, Image, Group, Subgroup } kind = Text;
        std::wstring text, style = L"caption", align, image, stacking = L"top";
        bool wrap = false, circle = false, noMargin = false;
        int maxLines = 0;
        double weight = 0;
        std::vector<TileNode> children;
    };

    struct TileFrame
    {
        bool showName = true;
        std::wstring background, peek, presentation, stacking = L"top";
        double backgroundOverlay = 0, peekOverlay = 0;
        std::vector<TileNode> nodes;
        std::vector<std::wstring> images;
        bool Empty() const { return background.empty() && peek.empty() && nodes.empty() && images.empty(); }
    };

    struct TileContent
    {
        std::wstring source;
        std::map<TileSize, TileFrame> frames;
    };

    struct Tile
    {
        std::wstring path, family, aumid, name, background;
        std::wstring gif;       // gif or any other picture, file name in Tiles\\Gif. thats all such a tile has
        TileSize size = TileSize::Medium;
        bool live = true;
        std::wstring badge;
        std::vector<TileContent> content;
        bool Packaged() const { return !aumid.empty() || !family.empty(); }
    };
    using TilePtr = std::shared_ptr<Tile>;

    struct TileGroup
    {
        std::wstring name;
        std::vector<TilePtr> tiles;
    };
    using GroupPtr = std::shared_ptr<TileGroup>;

    // app on the list, or a folder with apps
    struct App
    {
        std::wstring title, path, family, aumid;
        time_t added = 0;
        bool folder = false;
        std::vector<std::shared_ptr<App>> children;
        muxm::ImageSource icon{ nullptr };
        std::wstring Id() const { return aumid.empty() ? path : aumid; }
        std::wstring IconName() const { return folder ? L"*folder" : aumid.empty() ? path : L"shell:AppsFolder\\" + aumid; }
    };
    using AppPtr = std::shared_ptr<App>;

    // Layout.xml in and out
    class TileStore
    {
    public:
        std::vector<GroupPtr> groups;
        void Load();
        void Save() const;
        bool Empty() const;
        void DropEmpty();
        bool AddGif(std::filesystem::path const& file);
        static std::filesystem::path GifFile(std::wstring const& name);
        bool Pin(App const& app, GroupPtr group, int index);
        TilePtr Find(App const& app) const;
        void Unpin(TilePtr const& tile);
        GroupPtr GroupOf(TilePtr const& tile) const;
    };
}
