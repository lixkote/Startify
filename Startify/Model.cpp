#include "pch.h"
#include "Core.h"
#include "Model.h"
#include "Apps.h"

using namespace winrt::Windows::Data::Xml::Dom;

namespace st
{
    static bool Fits(std::set<std::pair<int, int>> const& taken, int bx, int by, int w, int h, int width, Slot& slot)
    {
        slot = { bx, by, w, h };
        if (w == 1)
        {
            for (int i = 0; i < 4; i++)
            {
                slot.x = bx + i % 2;
                slot.y = by + i / 2;
                if (!taken.count({ slot.x, slot.y })) return true;
            }
            return false;
        }
        if (bx + w > width) return false;
        for (int y = by; y < by + h; y++)
            for (int x = bx; x < bx + w; x++)
                if (taken.count({ x, y })) return false;
        return true;
    }

    // w10 grid: small tiles pack 4 into a 2x2 block, everything else snaps to blocks.
    // never goes back to fill older gaps, so the order you see is the order in the list
    std::vector<Slot> ArrangeTiles(std::vector<TileSize> const& sizes, int cells, int& rows)
    {
        std::vector<Slot> result;
        std::set<std::pair<int, int>> taken;
        int blocks = std::max(2, cells / 2), cursor = 0;
        rows = 0;
        for (TileSize s : sizes)
        {
            for (;; cursor++)
            {
                Slot slot;
                if (!Fits(taken, cursor % blocks * 2, cursor / blocks * 2, Columns(s), Rows(s), blocks * 2, slot)) continue;
                for (int y = slot.y; y < slot.y + slot.h; y++)
                    for (int x = slot.x; x < slot.x + slot.w; x++) taken.insert({ x, y });
                result.push_back(slot);
                rows = std::max(rows, slot.y + slot.h);
                break;
            }
        }
        return result;
    }

    // ---- Layout.xml

    static const wchar_t* SizeNames[] = { L"Small", L"Medium", L"Wide", L"Large" };

    static std::wstring Child(XmlElement const& e, const wchar_t* name)
    {
        auto n = e.SelectSingleNode(name);
        return n ? std::wstring(n.InnerText()) : std::wstring();
    }

    static std::wstring Escape(std::wstring_view s)
    {
        std::wstring r;
        for (wchar_t c : s)
        {
            if (c == L'&') r += L"&amp;";
            else if (c == L'<') r += L"&lt;";
            else if (c == L'>') r += L"&gt;";
            else if (c == L'"') r += L"&quot;";
            else r += c;
        }
        return r;
    }

    static std::filesystem::path LayoutFile() { return UserFolder() / L"Tiles" / L"Layout.xml"; }

    void TileStore::Load()
    {
        groups.clear();
        std::wstring text = ReadFile(LayoutFile());
        if (text.empty()) return;
        try
        {
            XmlDocument doc;
            doc.LoadXml(text);
            auto root = doc.DocumentElement();
            // old files have LiveTileEnabled=false everywhere cause it was a placeholder
            bool current = root.GetAttribute(L"Version") == L"2";
            for (auto const& gn : root.SelectNodes(L"TileGroup"))
            {
                auto ge = gn.as<XmlElement>();
                auto g = std::make_shared<TileGroup>();
                g->name = ge.GetAttribute(L"Name");
                for (auto const& tn : ge.SelectNodes(L"Tile"))
                {
                    auto te = tn.as<XmlElement>();
                    auto t = std::make_shared<Tile>();
                    t->path = Child(te, L"AppPath");
                    t->family = Child(te, L"UWPID");
                    t->aumid = Child(te, L"AUMID");
                    t->name = Child(te, L"DisplayName");
                    t->background = Child(te, L"CustomTileBackground");
                    t->gif = Child(te, L"GifTile");
                    t->live = !current || Child(te, L"LiveTileEnabled") != L"false";
                    std::wstring size = Child(te, L"Size");
                    for (int i = 0; i < 4; i++) if (Same(size, SizeNames[i])) t->size = (TileSize)i;
                    // big ones are for store apps, like in w10
                    if ((t->size == TileSize::Large || t->size == TileSize::Wide) && !t->Packaged() && t->gif.empty()) t->size = TileSize::Medium;
                    if (t->name.empty()) t->name = std::filesystem::path(t->path).stem();
                    g->tiles.push_back(t);
                }
                if (!g->tiles.empty()) groups.push_back(g);
            }
        }
        catch (...)
        {
            LogError(L"Layout.xml");
            // keep the broken one around, next save would wipe it
            std::error_code ec;
            std::filesystem::copy_file(LayoutFile(), UserFolder() / L"Tiles" / L"Layout.xml.bad", std::filesystem::copy_options::overwrite_existing, ec);
        }
    }

    void TileStore::Save() const
    {
        std::wstring x = L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<XmlRoot Version=\"2\">\r\n";
        auto add = [&](const wchar_t* name, std::wstring_view value)
        {
            x += std::wstring(L"      <") + name + L">" + Escape(value) + L"</" + name + L">\r\n";
        };
        for (auto& g : groups)
        {
            if (g->tiles.empty()) continue;
            x += L"  <TileGroup Name=\"" + Escape(g->name) + L"\">\r\n";
            for (auto& t : g->tiles)
            {
                x += L"    <Tile>\r\n";
                add(L"AppPath", t->path);
                add(L"UWPID", t->family);
                add(L"AUMID", t->aumid);
                add(L"DisplayName", t->name);
                add(L"Size", SizeNames[(int)t->size]);
                add(L"LiveTileEnabled", t->live ? L"true" : L"false");
                add(L"CustomTileBackground", t->background);
                if (!t->gif.empty()) add(L"GifTile", t->gif);
                x += L"    </Tile>\r\n";
            }
            x += L"  </TileGroup>\r\n";
        }
        x += L"</XmlRoot>\r\n";
        if (!WriteFile(LayoutFile(), x)) Log(L"couldnt save Layout.xml");
    }

    bool TileStore::Empty() const
    {
        for (auto& g : groups) if (!g->tiles.empty()) return false;
        return true;
    }

    void TileStore::DropEmpty() { std::erase_if(groups, [](GroupPtr const& g) { return g->tiles.empty(); }); }

    GroupPtr TileStore::GroupOf(TilePtr const& tile) const
    {
        for (auto& g : groups)
            if (std::find(g->tiles.begin(), g->tiles.end(), tile) != g->tiles.end()) return g;
        return nullptr;
    }

    TilePtr TileStore::Find(App const& app) const
    {
        for (auto& g : groups)
            for (auto& t : g->tiles)
                if (!app.aumid.empty() ? Same(t->aumid, app.aumid) : Same(t->path, app.path)) return t;
        return nullptr;
    }

    bool TileStore::Pin(App const& app, GroupPtr group, int index)
    {
        if (app.folder || Find(app)) return false;

        auto t = std::make_shared<Tile>();
        t->path = app.path;
        t->family = app.family;
        t->aumid = app.aumid;
        t->name = app.title;
        if (!group)
        {
            group = std::make_shared<TileGroup>();
            groups.push_back(group);
        }
        index = std::clamp(index, 0, (int)group->tiles.size());
        group->tiles.insert(group->tiles.begin() + index, t);
        Save();
        return true;
    }

    std::filesystem::path TileStore::GifFile(std::wstring const& name) { return UserFolder() / L"Tiles" / L"Gif" / std::filesystem::path(name).filename(); }

    // very important feature
    bool TileStore::AddGif(std::filesystem::path const& file)
    {
        UINT w, h;
        if (!PictureSize(file, w, h)) return false;
        auto t = std::make_shared<Tile>();
        t->name = file.stem();
        // our own copy, the original can go wherever it wants
        t->gif = std::to_wstring(std::chrono::system_clock::now().time_since_epoch().count()) + Lower(file.extension().wstring());
        std::error_code ec;
        std::filesystem::create_directories(GifFile(t->gif).parent_path(), ec);
        if (!std::filesystem::copy_file(file, GifFile(t->gif), ec) || ec) return false;
        if (groups.empty()) groups.push_back(std::make_shared<TileGroup>());
        groups.back()->tiles.push_back(t);
        Save();
        return true;
    }

    void TileStore::Unpin(TilePtr const& tile)
    {
        if (!tile->gif.empty())
        {
            std::error_code ec;
            std::filesystem::remove(GifFile(tile->gif), ec);
        }
        if (auto g = GroupOf(tile))
        {
            std::erase(g->tiles, tile);
            DropEmpty();
            Save();
        }
    }
}
