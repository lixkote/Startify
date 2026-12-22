#include "pch.h"
#include "Core.h"
#include "Live.h"
#include <winsqlite/winsqlite3.h>
#pragma comment(lib, "winsqlite3.lib")

namespace fs = std::filesystem;
using namespace winrt::Windows::Data::Xml::Dom;
using namespace mux;

namespace st
{
    // ---- images from other apps

    struct Assets
    {
        fs::path install, data;

        // the xml comes from other apps, dont let it walk out of its folder
        static fs::path Under(fs::path const& root, std::wstring rel)
        {
            if (root.empty()) return {};
            rel = rel.substr(0, rel.find(L'?'));
            wchar_t plain[2048];
            DWORD n = 2048;
            if (rel.size() < 2000 && SUCCEEDED(UrlUnescapeW(rel.data(), plain, &n, 0))) rel = plain;
            size_t i = rel.find_first_not_of(L"/\\");
            fs::path full = (root / (i == std::wstring::npos ? L"" : rel.substr(i))).lexically_normal();
            std::wstring prefix = root.lexically_normal().wstring() + L"\\";
            return full.wstring().size() > prefix.size() && Same(full.wstring().substr(0, prefix.size()), prefix) ? full : fs::path();
        }

        // logo.png on disk is usually logo.scale-200.png and friends
        static fs::path Qualified(fs::path const& file)
        {
            std::error_code ec;
            if (file.empty() || fs::is_regular_file(file, ec)) return file;
            fs::path best;
            int score = INT_MAX;
            std::wstring stem = Lower(file.stem().wstring() + L"."), ext = Lower(file.extension().wstring());
            for (auto it = fs::directory_iterator(file.parent_path(), ec); !ec && it != fs::directory_iterator(); it.increment(ec))
            {
                std::wstring name = Lower(it->path().filename().wstring());
                if (name.rfind(stem, 0) != 0 || Lower(it->path().extension().wstring()) != ext) continue;
                size_t at = name.find(L"scale-");
                int s = at == std::wstring::npos ? 800 : abs(_wtoi(name.c_str() + at + 6) - 200);
                if (name.find(L"contrast") != std::wstring::npos) s += 5000;
                if (s < score) { score = s; best = it->path(); }
            }
            return best;
        }

        std::wstring Resolve(std::wstring src, std::wstring const& base) const
        {
            if (src.empty()) return {};
            if (src.find(L':') == std::wstring::npos) src = (base.empty() ? L"ms-appx:///" : base) + src;
            std::wstring low = Lower(src);
            if (low.rfind(L"http://", 0) == 0 || low.rfind(L"https://", 0) == 0) return src;

            fs::path file;
            if (low.rfind(L"ms-appdata:", 0) == 0)
            {
                size_t a = low.find_first_not_of(L'/', 11), b = low.find(L'/', a);
                if (a == std::wstring::npos || b == std::wstring::npos) return {};
                std::wstring kind = low.substr(a, b - a);
                const wchar_t* sub = kind == L"roaming" ? L"RoamingState" : kind == L"temp" ? L"TempState" : kind == L"localcache" ? L"LocalCache" : L"LocalState";
                file = Under(data / sub, src.substr(b));
            }
            else if (low.rfind(L"ms-appx:", 0) == 0) file = Under(install, src.substr(8));
            else if (low.rfind(L"file:", 0) == 0)
            {
                wchar_t p[MAX_PATH];
                DWORD n = MAX_PATH;
                if (SUCCEEDED(PathCreateFromUrlW(src.c_str(), p, &n, 0)) && !PathIsUNCW(p)) file = p;
            }
            file = Qualified(file);
            return file.wstring();
        }
    };

    // ---- xml

    // some apps write hint-textstacking, some hint-textStacking
    static std::wstring Attr(IXmlNode const& e, std::wstring_view name)
    {
        auto map = e.Attributes();
        if (!map) return {};
        for (auto const& a : map) if (Same(a.NodeName(), name)) return std::wstring(winrt::unbox_value_or<winrt::hstring>(a.NodeValue(), L""));
        return {};
    }

    static double Num(std::wstring const& s, double fallback)
    {
        wchar_t* end;
        double d = wcstod(s.c_str(), &end);
        return s.empty() || *end ? fallback : d;
    }

    static std::wstring NameOf(IXmlNode const& n) { return n.NodeType() == NodeType::ElementNode ? Lower(n.NodeName()) : std::wstring(); }

    using Resolver = std::function<std::wstring(std::wstring const&)>;

    static std::optional<TileNode> Node(IXmlNode const& e, Resolver const& img)
    {
        std::wstring name = NameOf(e);
        TileNode n;
        n.align = Lower(Attr(e, L"hint-align"));
        if (name == L"text")
        {
            n.text = e.InnerText();
            if (n.text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return {};
            n.kind = TileNode::Text;
            if (auto s = Attr(e, L"hint-style"); !s.empty()) n.style = Lower(s);
            n.wrap = Attr(e, L"hint-wrap") == L"true";
            n.maxLines = (int)Num(Attr(e, L"hint-maxLines"), 0);
            return n;
        }
        if (name == L"image")
        {
            n.kind = TileNode::Image;
            n.image = img(Attr(e, L"src"));
            n.circle = Attr(e, L"hint-crop") == L"circle";
            n.noMargin = Attr(e, L"hint-removeMargin") == L"true";
            if (n.image.empty()) return {};
            return n;
        }
        if (name == L"group" || name == L"subgroup")
        {
            n.kind = name == L"group" ? TileNode::Group : TileNode::Subgroup;
            n.weight = Num(Attr(e, L"hint-weight"), 0);
            if (auto s = Attr(e, L"hint-textStacking"); !s.empty()) n.stacking = Lower(s);
            for (auto const& c : e.ChildNodes())
            {
                if (n.kind == TileNode::Group && NameOf(c) != L"subgroup") continue;
                if (auto child = Node(c, img)) n.children.push_back(*child);
            }
            // empty subgroups stay, apps use them as spacers
            if (n.kind == TileNode::Group && n.children.empty()) return {};
            return n;
        }
        return {};
    }

    static TileFrame Adaptive(IXmlNode const& b, Resolver const& img)
    {
        TileFrame f;
        f.presentation = Lower(Attr(b, L"hint-presentation"));
        if (auto s = Attr(b, L"hint-textStacking"); !s.empty()) f.stacking = Lower(s);
        double overlay = Num(Attr(b, L"hint-overlay"), 20);
        for (auto const& e : b.ChildNodes())
        {
            if (NameOf(e) == L"image")
            {
                std::wstring src = img(Attr(e, L"src")), place = Lower(Attr(e, L"placement"));
                if (src.empty()) continue;
                if (place == L"background")
                {
                    f.background = src;
                    f.backgroundOverlay = Num(Attr(e, L"hint-overlay"), overlay);
                    continue;
                }
                if (place == L"peek")
                {
                    f.peek = src;
                    f.peekOverlay = Num(Attr(e, L"hint-overlay"), 0);
                    continue;
                }
                if (!f.presentation.empty()) { f.images.push_back(src); continue; }
            }
            if (auto n = Node(e, img)) f.nodes.push_back(*n);
        }
        return f;
    }

    // the old win8 templates, good enough
    static TileFrame Legacy(IXmlNode const& b, std::wstring const& t, Resolver const& img)
    {
        TileFrame f;
        std::vector<std::wstring> images;
        std::vector<TileNode> lines;
        for (auto const& e : b.ChildNodes())
        {
            if (NameOf(e) == L"image") { if (auto s = img(Attr(e, L"src")); !s.empty()) images.push_back(s); }
            else if (auto n = Node(e, img)) lines.push_back(*n);
        }
        auto has = [&](const wchar_t* w) { return t.find(w) != std::wstring::npos; };
        for (size_t i = 0; i < lines.size(); i++)
        {
            lines[i].style = i == 0 && has(L"block") ? L"subheader" : i == 0 && lines.size() > 1 ? L"base" : L"caption";
            lines[i].wrap = lines.size() < 3 && !(i == 0 && lines.size() > 1);
        }
        if (images.size() > 1 && has(L"collection"))
        {
            if (lines.empty()) { f.presentation = L"photos"; f.images = images; return f; }
            f.peek = images[0];
        }
        else if (!images.empty())
        {
            if (has(L"peek")) f.peek = images[0];
            else if (has(L"smallimage"))
            {
                TileNode g, pic, side, i;
                i.kind = TileNode::Image;
                i.image = images[0];
                pic.kind = side.kind = TileNode::Subgroup;
                pic.weight = 33;
                pic.children = { i };
                side.children = lines;
                g.kind = TileNode::Group;
                g.children = { pic, side };
                f.nodes = { g };
                return f;
            }
            else
            {
                f.background = images[0];
                f.backgroundOverlay = lines.empty() ? 0 : 30;
                f.stacking = L"bottom";
            }
        }
        f.nodes = lines;
        return f;
    }

    static std::optional<TileSize> SizeOfTemplate(std::wstring const& t)
    {
        auto starts = [&](const wchar_t* p) { return t.rfind(p, 0) == 0; };
        if (starts(L"tilesmall") || starts(L"tilesquare71x71")) return TileSize::Small;
        if (starts(L"tilelarge") || starts(L"tilesquare310x310")) return TileSize::Large;
        if (starts(L"tilewide")) return TileSize::Wide;
        if (starts(L"tilemedium") || starts(L"tilesquare")) return TileSize::Medium;
        return {};
    }

    static std::optional<TileContent> Parse(std::wstring const& xml, Assets const& assets)
    {
        XmlDocument doc;
        doc.LoadXml(xml);
        auto visual = doc.SelectSingleNode(L"/tile/visual");
        if (!visual) return {};
        TileContent c;
        c.source = xml;
        for (auto const& b : visual.ChildNodes())
        {
            if (NameOf(b) != L"binding") continue;
            std::wstring t = Lower(Attr(b, L"template"));
            auto size = SizeOfTemplate(t);
            if (!size || c.frames.count(*size)) continue;
            std::wstring base = Attr(b, L"baseUri");
            if (base.empty()) base = Attr(visual, L"baseUri");
            Resolver img = [&](std::wstring const& s) { return assets.Resolve(s, base); };
            bool adaptive = t == L"tilesmall" || t == L"tilemedium" || t == L"tilewide" || t == L"tilelarge";
            TileFrame f = adaptive ? Adaptive(b, img) : Legacy(b, t, img);
            std::wstring brand = Lower(Attr(b, L"branding"));
            if (brand.empty()) brand = Lower(Attr(visual, L"branding"));
            f.showName = brand != L"none" && brand != L"logo";
            if (!f.Empty()) c.frames[*size] = f;
        }
        if (c.frames.empty()) return {};
        return c;
    }

    // ---- wpndatabase.db
    // windows keeps every tile and badge update there even on w11 where nothing shows them.
    // same trick as live tiles anywhere, copy the db and read that

    static std::wstring Decode(const BYTE* b, int n)
    {
        std::wstring s;
        if (n > 1 && ((b[0] == 0xFF && b[1] == 0xFE) || (b[0] == '<' && b[1] == 0))) s.assign((const wchar_t*)b, n / 2);
        else s = winrt::to_hstring(std::string_view((const char*)b, n));
        size_t from = s.find(L'<'), to = s.rfind(L'>');
        return from == std::wstring::npos || to == std::wstring::npos ? L"" : s.substr(from, to - from + 1);
    }

    std::map<std::wstring, LiveData> ReadLiveTiles(std::vector<std::wstring> const& aumids)
    {
        std::map<std::wstring, LiveData> result;
        std::error_code ec;
        fs::path local = CacheFolder().parent_path(), work = CacheFolder() / L"wpn";
        fs::path from = local / L"Microsoft\\Windows\\Notifications\\wpndatabase.db", db = work / L"wpn.db";
        auto with = [](fs::path p, const wchar_t* tail) { p += tail; return p; };
        fs::create_directories(work, ec);
        if (!fs::copy_file(from, db, fs::copy_options::overwrite_existing, ec)) return result;
        // without -shm sqlite rebuilds the index from the wal, a stale one would be worse
        fs::remove(with(db, L"-shm"), ec);
        if (!fs::copy_file(with(from, L"-wal"), with(db, L"-wal"), fs::copy_options::overwrite_existing, ec)) fs::remove(with(db, L"-wal"), ec);

        std::map<std::wstring, Assets> wanted;
        for (auto& a : aumids)
        {
            Assets as;
            std::wstring family = a.substr(0, a.find(L'!'));
            as.data = local / L"Packages" / family;
            try
            {
                for (auto const& p : winrt::Windows::Management::Deployment::PackageManager().FindPackagesForUser(L"", family))
                    as.install = std::wstring(p.InstalledPath());
            }
            catch (...) {}
            wanted[Lower(a)] = as;
        }

        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        long long now = (long long)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
        sqlite3* conn = nullptr;
        sqlite3_stmt* st = nullptr;
        const char* sql =
            "SELECT h.PrimaryId, n.Type, n.Payload, n.ExpiryTime FROM Notification n "
            "JOIN NotificationHandler h ON h.RecordId = n.HandlerId "
            "WHERE n.Type IN ('tile','badge') ORDER BY n.ArrivalTime DESC";
        if (sqlite3_open_v2(winrt::to_string(db.wstring()).c_str(), &conn, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK
            && sqlite3_prepare_v2(conn, sql, -1, &st, nullptr) == SQLITE_OK)
        {
            while (sqlite3_step(st) == SQLITE_ROW)
            {
                long long expiry = sqlite3_column_int64(st, 3);
                if (expiry > 0 && expiry < now) continue;
                auto id = (const char*)sqlite3_column_text(st, 0);
                auto type = (const char*)sqlite3_column_text(st, 1);
                auto blob = (const BYTE*)sqlite3_column_blob(st, 2);
                int size = sqlite3_column_bytes(st, 2);
                if (!id || !type || !blob || !size) continue;
                std::wstring key = Lower(winrt::to_hstring(id));
                auto app = wanted.find(key);
                if (app == wanted.end()) continue;
                std::wstring xml = Decode(blob, size);
                LiveData& d = result[key];
                try
                {
                    if (!strcmp(type, "badge"))
                    {
                        if (!d.badge.empty()) continue;
                        XmlDocument doc;
                        doc.LoadXml(xml);
                        d.badge = Attr(doc.DocumentElement(), L"value");
                        if (d.badge == L"0" || Same(d.badge, L"none")) d.badge.clear();
                    }
                    else if (d.content.size() < 5)
                        if (auto c = Parse(xml, app->second)) d.content.push_back(*c);
                }
                catch (...) {}  // broken xml from some app, skip
            }
        }
        else Log(L"wpndatabase: " + std::wstring(winrt::to_hstring(conn ? sqlite3_errmsg(conn) : "no db")));
        sqlite3_finalize(st);
        sqlite3_close(conn);
        return result;
    }

    // ---- drawing

    static muxm::ImageSource Bitmap(std::wstring const& src)
    {
        muxm::Imaging::BitmapImage b;
        try { b.UriSource(wf::Uri(src)); }
        catch (...) {}
        return b;
    }

    static VerticalAlignment Stacking(std::wstring const& s)
    {
        return s == L"center" ? VerticalAlignment::Center : s == L"bottom" ? VerticalAlignment::Bottom : VerticalAlignment::Top;
    }

    static FrameworkElement Picture(std::wstring const& src, double overlay)
    {
        muxc::Grid g;
        muxc::Image i;
        i.Source(Bitmap(src));
        i.Stretch(muxm::Stretch::UniformToFill);
        i.HorizontalAlignment(HorizontalAlignment::Center);
        i.VerticalAlignment(VerticalAlignment::Center);
        g.Children().Append(i);
        if (overlay > 0)
        {
            muxs::Rectangle r;
            r.Fill(muxm::SolidColorBrush({ (BYTE)(255 * std::min(overlay, 100.0) / 100), 0, 0, 0 }));
            g.Children().Append(r);
        }
        return g;
    }

    static bool Eat(std::wstring& s, std::wstring_view tail)
    {
        if (s.size() < tail.size() || s.substr(s.size() - tail.size()) != tail) return false;
        s.resize(s.size() - tail.size());
        return true;
    }

    static FrameworkElement Draw(TileNode const& n)
    {
        if (n.kind == TileNode::Text)
        {
            std::wstring style = n.style;
            bool subtle = Eat(style, L"subtle"), numeral = Eat(style, L"numeral");
            muxc::TextBlock t;
            t.Text(n.text);
            t.TextWrapping(n.wrap ? TextWrapping::Wrap : TextWrapping::NoWrap);
            t.TextTrimming(TextTrimming::CharacterEllipsis);
            t.Opacity(subtle ? 0.6 : 1);
            t.MaxLines(n.maxLines);
            double size = style == L"body" || style == L"base" ? 14 : style == L"subtitle" ? 20 : style == L"title" ? 24
                : style == L"subheader" ? 34 : style == L"header" ? 46 : 12;
            t.FontSize(size);
            if (style == L"base") t.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiBold());
            else if (style == L"title") t.FontWeight(winrt::Microsoft::UI::Text::FontWeights::SemiLight());
            else if (size > 30) t.FontWeight(winrt::Microsoft::UI::Text::FontWeights::Light());
            if (numeral) t.LineHeight(size);
            if (n.align == L"center") t.TextAlignment(TextAlignment::Center);
            else if (n.align == L"right") t.TextAlignment(TextAlignment::Right);
            return t;
        }
        if (n.kind == TileNode::Image)
        {
            Thickness margin = n.noMargin ? Thickness{} : Thickness{ 0, 4, 0, 4 };
            if (n.circle)
            {
                muxc::Border b;
                muxm::ImageBrush brush;
                brush.ImageSource(Bitmap(n.image));
                brush.Stretch(muxm::Stretch::UniformToFill);
                b.Margin(margin);
                b.Background(brush);
                b.SizeChanged([](Object const& s, SizeChangedEventArgs const& e)
                {
                    auto me = s.as<muxc::Border>();
                    double w = e.NewSize().Width;
                    me.Height(w);
                    me.CornerRadius({ w / 2, w / 2, w / 2, w / 2 });
                });
                return b;
            }
            muxc::Image i;
            i.Source(Bitmap(n.image));
            i.Margin(margin);
            bool plain = n.align == L"left" || n.align == L"center" || n.align == L"right";
            i.Stretch(plain ? muxm::Stretch::None : muxm::Stretch::Uniform);
            if (plain) i.HorizontalAlignment(n.align == L"left" ? HorizontalAlignment::Left : n.align == L"right" ? HorizontalAlignment::Right : HorizontalAlignment::Center);
            return i;
        }
        if (n.kind == TileNode::Group)
        {
            muxc::Grid g;
            g.ColumnSpacing(8);
            double used = 0;
            int free = 0, at = 0;
            for (auto& c : n.children) c.weight > 0 ? (void)(used += c.weight) : (void)free++;
            for (auto& c : n.children)
            {
                // no weight = share of whats left from 100, same as the docs say
                double w = c.weight > 0 ? c.weight : used > 0 ? std::max(1.0, (100 - used) / free) : 1;
                muxc::ColumnDefinition col;
                col.Width({ w, GridUnitType::Star });
                g.ColumnDefinitions().Append(col);
                auto child = Draw(c);
                muxc::Grid::SetColumn(child, at++);
                g.Children().Append(child);
            }
            return g;
        }
        muxc::StackPanel s;
        s.VerticalAlignment(Stacking(n.stacking));
        for (auto& c : n.children) s.Children().Append(Draw(c));
        return s;
    }

    static FrameworkElement DrawBody(TileFrame const& f, TileSize size)
    {
        muxc::Grid root;
        bool image = !f.background.empty();
        if (image) root.Children().Append(Picture(f.background, f.backgroundOverlay));
        muxc::StackPanel s;
        // leave the bottom line for the app name
        s.Margin({ 8, 6, 8, f.showName && size != TileSize::Small ? 24.0 : 6.0 });
        s.VerticalAlignment(Stacking(f.stacking));
        if (image) s.RequestedTheme(ElementTheme::Dark);
        for (auto& n : f.nodes) s.Children().Append(Draw(n));
        root.Children().Append(s);
        return root;
    }

    static FrameworkElement DrawPeople(TileFrame const& f, TileSize size)
    {
        muxc::Canvas root;
        int cols = size == TileSize::Wide ? 5 : 3;
        double d = WidthOf(size) / (cols + 0.6);
        int max = cols * (int)std::ceil(HeightOf(size) / d);
        for (int i = 0; i < (int)f.images.size() && i < max; i++)
        {
            muxs::Ellipse dot;
            muxm::ImageBrush brush;
            brush.ImageSource(Bitmap(f.images[i]));
            brush.Stretch(muxm::Stretch::UniformToFill);
            dot.Width(d - 4);
            dot.Height(d - 4);
            dot.Fill(brush);
            int row = i / cols;
            muxc::Canvas::SetLeft(dot, i % cols * d + (row % 2 == 0 ? 4 : d * 0.5));
            muxc::Canvas::SetTop(dot, row * d + 4);
            root.Children().Append(dot);
        }
        return root;
    }

    LiveView::LiveView()
    {
        IsHitTestVisible(false);
        // raw this is fine, timer dies with us
        timer.Tick([this](auto&&, auto&&)
        {
            if (pages.size() < 2) return;
            index = (index + 1) % pages.size();
            Present(Config::Get().Flag(L"Animations"));
            UpdateTimer();
        });
        SizeChanged([](Object const& s, SizeChangedEventArgs const& e)
        {
            muxm::RectangleGeometry clip;
            clip.Rect({ 0, 0, e.NewSize().Width, e.NewSize().Height });
            s.as<UIElement>().Clip(clip);
        });
    }

    void LiveView::Play(bool on)
    {
        if (playing == on) return;
        playing = on;
        UpdateTimer();
    }

    void LiveView::UpdateTimer()
    {
        timer.Stop();
        if (!playing || pages.size() < 2) return;
        // bit of jitter so they dont all flip at once
        timer.Interval(std::chrono::milliseconds(5000 + rand() % 3000));
        timer.Start();
    }

    bool LiveView::Show(std::vector<TileContent> const& queue, TileSize size)
    {
        pages.clear();
        index = 0;
        current = nullptr;
        Children().Clear();
        for (auto& c : queue)
        {
            auto it = c.frames.find(size);
            if (it == c.frames.end()) continue;
            TileFrame f = it->second;
            if (f.presentation == L"photos" && !f.images.empty())
            {
                for (size_t i = 0; i < f.images.size() && i < 12; i++)
                    pages.push_back({ [src = f.images[i]] { return Picture(src, 0); }, f.showName, true });
                continue;
            }
            if (f.presentation == L"people" && !f.images.empty())
            {
                pages.push_back({ [f, size] { return DrawPeople(f, size); }, f.showName, false });
                continue;
            }
            if (!f.peek.empty()) pages.push_back({ [f] { return Picture(f.peek, f.peekOverlay); }, f.showName, true });
            if (!f.background.empty() || !f.nodes.empty()) pages.push_back({ [f, size] { return DrawBody(f, size); }, f.showName, !f.background.empty() });
        }
        if (!pages.empty()) Present(false);
        UpdateTimer();
        return !pages.empty();
    }

    static void Slide(muxa::Storyboard const& sb, muxm::TranslateTransform const& t, double from, double to)
    {
        muxa::DoubleAnimation a;
        a.From(from);
        a.To(to);
        a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(550)));
        muxa::ExponentialEase ease;
        ease.Exponent(5);
        ease.EasingMode(muxa::EasingMode::EaseInOut);
        a.EasingFunction(ease);
        muxa::Storyboard::SetTarget(a, t);
        muxa::Storyboard::SetTargetProperty(a, L"Y");
        sb.Children().Append(a);
    }

    void LiveView::Present(bool animate)
    {
        auto& page = pages[index];
        auto old = current;
        FrameworkElement fresh{ nullptr };
        try { fresh = page.build(); }
        catch (...) { LogError(L"live tile"); return; }

        Children().Append(fresh);
        current = fresh;
        if (pageShown) pageShown(page.showName, page.onImage);

        auto drop = [weak = get_weak(), old]
        {
            auto me = weak.get();
            uint32_t at;
            if (me && old && me->Children().IndexOf(old, at)) me->Children().RemoveAt(at);
        };
        double h = ActualHeight();
        if (!animate || !old || h < 1) { drop(); return; }

        muxm::TranslateTransform in, out;
        fresh.RenderTransform(in);
        old.RenderTransform(out);
        muxa::Storyboard sb;
        Slide(sb, in, h, 0);
        Slide(sb, out, 0, -h);
        sb.Completed([drop](auto&&, auto&&) { drop(); });
        sb.Begin();
    }
}
