#include "pch.h"
#include "Core.h"
// store project type links next to nothing by default
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "Ole32.lib")

namespace fs = std::filesystem;

namespace st
{
    static const std::pair<const wchar_t*, const wchar_t*> Defaults[] =
    {
        { L"ReplaceStart", L"true" },
        { L"Theme", L"Default" },    // or Flat, Classic, Windows10
        { L"RoundCorners", L"true" },
        { L"ColorTiles", L"false" },
        { L"AutoColorTiles", L"true" },
        { L"TileColor", L"Accent" },    // or Custom, Blue, Icon
        { L"CustomTileColor", L"#0078D7" },    // or #AARRGGBB
        { L"SubtleTileColors", L"false" },
        { L"TileTransparency", L"0" },
        { L"BottomBar", L"false" },
        // experimental ones
        { L"TrayFlyouts", L"false" },
        { L"OldActionCenter", L"false" },
        { L"DockedActionCenter", L"false" },
        { L"OldBell", L"false" },
        { L"DockedDesign", L"false" },
        { L"DisplayTiles", L"true" },
        { L"ShowAppList", L"true" },
        { L"MoreTiles", L"false" },
        { L"ShowRecentlyAdded", L"true" },
        { L"ShowMostUsed", L"true" },
        { L"LiveTiles", L"true" },
        { L"HoverEffect", L"Ripple" },
        { L"RainbowColors", L"Rainbow" },    // or Icon, Accent
        { L"PressEffect", L"true" },
        { L"Animations", L"true" },
        { L"AnimateStartButton", L"true" },
        { L"MenuColumns", L"1" },
        { L"MenuHeight", L"640" },
        { L"RunAtStartup", L"true" },
        { L"ShowSettingsButton", L"true" },
        { L"ShowControlPanelButton", L"false" },
        { L"ShowExplorerButton", L"true" },
        { L"ShowDocumentsButton", L"true" },
        { L"ShowDownloadsButton", L"true" },
        { L"ShowMusicButton", L"false" },
        { L"ShowPicturesButton", L"false" },
        { L"ShowMoviesButton", L"false" },
        { L"ShowNetworkButton", L"false" },
        { L"ShowPersonalFolderButton", L"false" },
    };

    static std::wstring Trim(std::wstring s)
    {
        auto bad = [](wchar_t c) { return iswspace(c) || c == 0xFEFF; };
        while (!s.empty() && bad(s.back())) s.pop_back();
        size_t i = 0;
        while (i < s.size() && bad(s[i])) i++;
        return s.substr(i);
    }

    bool Same(std::wstring_view a, std::wstring_view b)
    {
        return CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL;
    }

    std::wstring Lower(std::wstring_view s)
    {
        std::wstring r(s);
        if (!r.empty()) CharLowerBuffW(r.data(), (DWORD)r.size());
        return r;
    }

    static fs::path Known(REFKNOWNFOLDERID id)
    {
        PWSTR p = nullptr;
        fs::path r;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
        CoTaskMemFree(p);
        return r;
    }

    fs::path UserFolder() { static fs::path p = Known(FOLDERID_Profile) / L"Startify"; return p; }
    fs::path CacheFolder() { static fs::path p = Known(FOLDERID_LocalAppData) / L"Startify"; return p; }

    fs::path ExeFolder()
    {
        wchar_t p[MAX_PATH]{};
        GetModuleFileNameW(nullptr, p, MAX_PATH);
        return fs::path(p).parent_path();
    }

    std::wstring ReadFile(fs::path const& file)
    {
        std::ifstream in(file, std::ios::binary);
        if (!in) return {};
        std::string raw((std::istreambuf_iterator<char>(in)), {});
        std::wstring s(winrt::to_hstring(raw));
        if (!s.empty() && s[0] == 0xFEFF) s.erase(0, 1);
        return s;
    }

    bool WriteFile(fs::path const& file, std::wstring_view text)
    {
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
        fs::path tmp = file;
        tmp += L".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return false;
            std::string raw = winrt::to_string(text);
            out.write(raw.data(), raw.size());
            if (!out) return false;
        }
        return MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }

    void Log(std::wstring_view text)
    {
        static std::mutex gate;
        std::lock_guard lock(gate);
        static fs::path file = []
        {
            // dev builds log next to the exe, installed ones cant write there
            fs::path p = ExeFolder() / L"startify.log";
            std::ofstream probe(p, std::ios::app);
            if (probe) return p;
            std::error_code ec;
            fs::create_directories(CacheFolder(), ec);
            return CacheFolder() / L"startify.log";
        }();
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t stamp[40];
        swprintf_s(stamp, L"%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        std::error_code ec;
        bool big = fs::file_size(file, ec) > 512 * 1024 && !ec;
        std::ofstream out(file, std::ios::binary | (big ? std::ios::trunc : std::ios::app));
        out << winrt::to_string(stamp) << winrt::to_string(text) << "\r\n";
    }

    void LogError(std::wstring_view where)
    {
        Log(std::wstring(where) + L": " + std::wstring(winrt::to_message()));
    }

    // ---- config

    Config& Config::Get()
    {
        static Config c;
        static bool once = (c.Load(), true);
        (void)once;
        return c;
    }

    void Config::Load()
    {
        std::vector<std::pair<std::wstring, std::wstring>> fresh;
        std::wstringstream in(ReadFile(UserFolder() / L"Settings.cfg"));
        for (std::wstring line; std::getline(in, line);)
        {
            size_t eq = line.find(L'=');
            if (eq != std::wstring::npos && eq > 0) fresh.emplace_back(Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)));
        }
        values = std::move(fresh);
    }

    std::wstring Config::Text(std::wstring_view key) const
    {
        for (auto& [k, v] : values) if (Same(k, key) && !v.empty()) return v;
        for (auto& [k, v] : Defaults) if (Same(k, key)) return v;
        return {};
    }

    std::set<std::wstring> Config::Hidden() const
    {
        std::set<std::wstring> r;
        std::wstringstream in(Text(L"HiddenApps"));
        for (std::wstring id; std::getline(in, id, L'|');) if (!id.empty()) r.insert(Lower(id));
        return r;
    }

    std::wstring Config::AppList() const
    {
        auto v = Text(L"AppList");
        // used to be just on or off
        return !v.empty() ? v : Flag(L"ShowAppList") ? L"Visible" : L"Off";
    }

    bool Config::Flag(std::wstring_view key) const { return Same(Text(key), L"true"); }
    double Config::Number(std::wstring_view key) const { return _wtof(Text(key).c_str()); }

    void Config::Set(std::vector<std::pair<std::wstring, std::wstring>> const& changes)
    {
        Load();
        for (auto& c : changes)
        {
            auto it = std::find_if(values.begin(), values.end(), [&](auto& v) { return Same(v.first, c.first); });
            if (it == values.end()) values.push_back(c);
            else it->second = c.second;
        }
        Save();
    }

    void Config::Save() const
    {
        std::wstring out;
        for (auto& [k, v] : Defaults) out += std::wstring(k) + L"=" + Text(k) + L"\r\n";
        // keys we dont know stay
        for (auto& [k, v] : values)
        {
            bool known = false;
            for (auto& d : Defaults) known |= Same(d.first, k);
            if (!known) out += k + L"=" + v + L"\r\n";
        }
        if (!WriteFile(UserFolder() / L"Settings.cfg", out)) Log(L"couldnt save Settings.cfg");
    }

    // ---- registry

    static const wchar_t* PersonalizeKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    static const wchar_t* AccentKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
    static const wchar_t* AdvancedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
    static const wchar_t* DwmKey = L"Software\\Microsoft\\Windows\\DWM";

    static DWORD Dword(const wchar_t* key, const wchar_t* name, DWORD fallback)
    {
        DWORD v = 0, size = sizeof(v);
        return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS ? v : fallback;
    }

    Look Look::Read()
    {
        Look l;
        l.light = Dword(PersonalizeKey, L"SystemUsesLightTheme", 1) != 0;
        l.accent = Dword(PersonalizeKey, L"ColorPrevalence", 0) != 0;
        l.transparency = Dword(PersonalizeKey, L"EnableTransparency", 1) != 0;
        // not there until you touch the setting, w11 default is center
        l.centered = Dword(AdvancedKey, L"TaskbarAl", 1) != 0;
        l.trackApps = Dword(AdvancedKey, L"Start_TrackProgs", 1) != 0;

        // 8x rgba: light3 light2 light1 accent dark1 dark2 dark3 + something
        BYTE p[32]{};
        DWORD size = sizeof(p);
        if (RegGetValueW(HKEY_CURRENT_USER, AccentKey, L"AccentPalette", RRF_RT_REG_BINARY, nullptr, p, &size) == ERROR_SUCCESS && size >= 24)
            l.accentDark = { 255, p[20], p[21], p[22] };
        else if (DWORD c = Dword(DwmKey, L"AccentColor", 0))
        {
            auto dark = [](DWORD v) { return (BYTE)((v & 0xFF) * 6 / 10); };
            l.accentDark = { 255, dark(c), dark(c >> 8), dark(c >> 16) };
        }
        return l;
    }

    // 26h2 lets you move it again
    Edge TaskbarEdge(HMONITOR monitor)
    {
        MONITORINFO m{ sizeof(m) };
        if (!GetMonitorInfoW(monitor, &m)) return Edge::Bottom;
        // the space it takes says it best
        int taken = 0;
        Edge e = Edge::Bottom;
        if (m.rcWork.bottom < m.rcMonitor.bottom) taken++;
        if (m.rcWork.top > m.rcMonitor.top) { taken++; e = Edge::Top; }
        if (m.rcWork.left > m.rcMonitor.left) { taken++; e = Edge::Left; }
        if (m.rcWork.right < m.rcMonitor.right) { taken++; e = Edge::Right; }
        if (taken == 1) return e;
        // hides itself or theres another bar, look at the window
        for (auto name : { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd" })
            for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, name, nullptr));)
            {
                RECT r;
                if (MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) != monitor || !GetWindowRect(h, &r)) continue;
                if (r.right - r.left >= r.bottom - r.top) return r.top + r.bottom < m.rcMonitor.top + m.rcMonitor.bottom ? Edge::Top : Edge::Bottom;
                return r.left + r.right < m.rcMonitor.left + m.rcMonitor.right ? Edge::Left : Edge::Right;
            }
        return Edge::Bottom;
    }

    void WatchLook(winrt::Microsoft::UI::Dispatching::DispatcherQueue const& ui, std::function<void()> changed)
    {
        std::thread([ui, changed]
        {
            const wchar_t* names[] = { PersonalizeKey, AccentKey, AdvancedKey, DwmKey };
            HKEY keys[4]{};
            HANDLE events[4]{};
            auto arm = [&](int i) { RegNotifyChangeKeyValue(keys[i], FALSE, REG_NOTIFY_CHANGE_LAST_SET, events[i], TRUE); };
            for (int i = 0; i < 4; i++)
            {
                events[i] = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                if (RegOpenKeyExW(HKEY_CURRENT_USER, names[i], 0, KEY_NOTIFY, &keys[i]) == ERROR_SUCCESS) arm(i);
            }
            Look last = Look::Read();
            for (;;)
            {
                DWORD r = WaitForMultipleObjects(4, events, FALSE, INFINITE);
                if (r >= WAIT_OBJECT_0 + 4) return;
                arm(r - WAIT_OBJECT_0);
                // theme switch writes a whole bunch of values
                while ((r = WaitForMultipleObjects(4, events, FALSE, 150)) < WAIT_OBJECT_0 + 4) arm(r - WAIT_OBJECT_0);
                Look now = Look::Read();
                if (now == last) continue;
                last = now;
                ui.TryEnqueue([changed] { changed(); });
            }
        }).detach();
    }

    // ---- language

    winrt::hstring Tr(std::wstring_view english)
    {
        static const bool polish = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_POLISH;
        static const std::map<std::wstring, const wchar_t*, std::less<>> pl =
        {
            { L"Unpin group from Start", L"Odepnij grupę od obszaru startowego" },
            { L"Unpin from Start", L"Odepnij od obszaru startowego" },
            { L"Pin to Start", L"Przypnij do obszaru startowego" },
            { L"Pin to taskbar", L"Przypnij do paska zadań" },
            { L"Unpin from taskbar", L"Odepnij od paska zadań" },
            { L"Rate and review", L"Oceń i zrecenzuj" },
            { L"Resize", L"Zmień rozmiar" },
            { L"Small", L"Mały" },
            { L"Medium", L"Średni" },
            { L"Wide", L"Szeroki" },
            { L"Large", L"Duży" },
            { L"More", L"Więcej" },
            { L"Turn Live Tile off", L"Wyłącz dynamiczny kafelek" },
            { L"Turn Live Tile on", L"Włącz dynamiczny kafelek" },
            { L"Run as administrator", L"Uruchom jako administrator" },
            { L"Open file location", L"Otwórz lokalizację pliku" },
            { L"App settings", L"Ustawienia aplikacji" },
            { L"Uninstall", L"Odinstaluj" },
            { L"Startify settings", L"Ustawienia Startify" },
            { L"Exit Startify", L"Zamknij Startify" },
            { L"Change account settings", L"Zmień ustawienia konta" },
            { L"Lock", L"Zablokuj" },
            { L"Sign out", L"Wyloguj" },
            { L"Personal folder", L"Folder osobisty" },
            { L"Documents", L"Dokumenty" },
            { L"Downloads", L"Pobrane" },
            { L"Music", L"Muzyka" },
            { L"Pictures", L"Obrazy" },
            { L"Videos", L"Wideo" },
            { L"Network", L"Sieć" },
            { L"Control Panel", L"Panel sterowania" },
            { L"File Explorer", L"Eksplorator plików" },
            { L"Settings", L"Ustawienia" },
            { L"Power", L"Zasilanie" },
            { L"Sleep", L"Uśpij" },
            { L"Hibernate", L"Hibernuj" },
            { L"Shut down", L"Zamknij" },
            { L"Restart", L"Uruchom ponownie" },
            { L"Expand", L"Rozwiń" },
            { L"Recently added", L"Ostatnio dodane" },
            { L"Most used", L"Najczęściej używane" },
            { L"Name group", L"Nazwij grupę" },
            { L"Menu", L"Menu" },
            { L"Show tiles", L"Pokazuj kafelki" },
            { L"Experimental features", L"Funkcje eksperymentalne" },
            { L"Additional Windows 11 shell modifications & tweaks", L"Dodatkowe modyfikacje powłoki Windows 11" },
            { L"Enable Windows 11 21996 action center", L"Centrum akcji z Windows 11 21996" },
            { L"Dock it to the taskbar", L"Przyklej je do paska zadań" },
            { L"No gap and no rounded corners around the action center", L"Bez odstępu i zaokrągleń wokół centrum akcji" },
            { L"Notifications, media and quick actions in one panel. May not work on every build", L"Powiadomienia, multimedia i szybkie akcje w jednym panelu. Może nie działać na każdej kompilacji" },
            { L"Modernize Windows 10 tray flyouts", L"Unowocześnij flyouty w trayu z Windows 10" },
            { L"Windows 10 notification icon", L"Ikona powiadomień z Windows 10" },
            { L"For StartAllBack users. A speech bubble on the taskbar instead of the bell", L"Dla użytkowników StartAllBack. Dymek na pasku zadań zamiast dzwonka" },
            { L"For StartAllBack users. Volume, clock and network for now", L"Dla użytkowników StartAllBack. Na razie głośność, zegar i sieć" },
            { L"Replace the Start menu", L"Włącz podmianę menu Start" },
            { L"When it's off you get the Windows one back. These settings are also in Control Panel", L"Po wyłączeniu wraca menu z Windowsa. Te ustawienia są też w Panelu sterowania" },
            { L"Theme", L"Motyw" },
            { L"Themes", L"Motywy" },
            { L"Default", L"Domyślny" },
            { L"Default (no shading)", L"Domyślny (bez cieniowania)" },
            { L"Classic Startify", L"Klasyczne Startify" },
            { L"Windows 10 recreation", L"Rekreacja Windowsa 10" },
            { L"Rounded corners", L"Zaokrąglone rogi" },
            { L"Colored tiles", L"Kolorowe kafelki" },
            { L"Every tile also gets its own color in its menu", L"Każdy kafelek dostaje też własny kolor w swoim menu" },
            { L"Color tiles automatically", L"Automatyczne kolorowanie" },
            { L"Color", L"Kolor" },
            { L"Custom", L"Własny" },
            { L"Blue from Windows 10 (2015)", L"Niebieski z Windows 10 (2015)" },
            { L"More subtle colors", L"Bardziej subtelne kolory" },
            { L"Color transparency", L"Przezroczystość koloru" },
            { L"Like the system accent", L"Akcent systemu" },
            { L"Like the tile icon", L"Jak ikona kafelka" },
            { L"Tile color", L"Kolor kafelka" },
            { L"No color", L"Bez koloru" },
            { L"Left bar at the bottom", L"Lewy pasek na dole" },
            { L"App list", L"Lista aplikacji" },
            { L"Hidden one opens with a button on the left bar", L"Ukrytą otwiera przycisk na lewym pasku" },
            { L"Visible", L"Widoczna" },
            { L"Hidden", L"Ukryta" },
            { L"Disabled", L"Wyłączona" },
            { L"Pinned tiles", L"Przypięte kafelki" },
            { L"All apps", L"Wszystkie aplikacje" },
            { L"Show more tiles in a column", L"Więcej kafelków w kolumnie" },
            { L"Show recently added apps", L"Pokazuj ostatnio dodane aplikacje" },
            { L"Hide apps from the list", L"Ukryj aplikacje na liście" },
            { L"Tick the ones you don't want to see", L"Zaznacz te, których nie chcesz widzieć" },
            { L"Search", L"Szukaj" },
            { L"Show most used apps", L"Pokazuj najczęściej używane aplikacje" },
            { L"Stick the menu to the taskbar", L"Przyklej menu do paska zadań" },
            { L"Animations", L"Animacje" },
            { L"Tiles", L"Kafelki" },
            { L"Live tiles and badges", L"Dynamiczne kafelki i plakietki" },
            { L"Hover effect", L"Efekt po najechaniu" },
            { L"Off", L"Wyłączony" },
            { L"GIF or picture tile", L"Kafelek z GIF-em lub obrazkiem" },
            { L"Add GIF or picture", L"Dodaj GIF lub obrazek" },
            { L"Does nothing, but damn, it really looks cool! :D", L"Nic nie robi ale jak wygląda! xD" },
            { L"Windows can't open that one", L"Windows nie umie tego otworzyć" },
            { L"Rainbow effects use", L"Efekty tęczowe używają" },
            { L"Diverse and connected, Aurora, Stardust", L"Diverse and connected, Zorza, Gwiezdny pył" },
            { L"Rainbow colors", L"Kolorów tęczy" },
            { L"Tile icon color", L"Koloru ikony kafelka" },
            { L"System accent color", L"Koloru akcentu systemu" },
            { L"Windows 10 reveal", L"Podświetlenie z Windows 10" },
            { L"Lift", L"Uniesienie" },
            { L"Slime", L"Slime" },
            { L"Liquid glass", L"Płynne szkło" },
            { L"Ripple", L"Woda" },
            { L"Mosaic", L"Mozaika" },
            { L"Aurora", L"Zorza" },
            { L"Stardust", L"Gwiezdny pył" },
            { L"Bounce", L"Odbicie" },
            { L"Squish tiles when pressed", L"Ściskaj kafelek po naciśnięciu" },
            { L"Animate the Start button on the taskbar", L"Animuj przycisk Start na pasku zadań" },
            { L"Left bar", L"Lewy pasek" },
            { L"System", L"System" },
            { L"Start with Windows", L"Uruchamiaj z systemem" },
            { L"This app and its related info will be uninstalled.", L"Ta aplikacja i powiązane z nią informacje zostaną odinstalowane." },
        };
        if (polish)
        {
            auto it = pl.find(english);
            if (it != pl.end()) return it->second;
        }
        return winrt::hstring(english);
    }

    void TranslateMenu(wf::Collections::IVector<muxc::MenuFlyoutItemBase> const& items)
    {
        for (auto const& i : items)
        {
            if (auto sub = i.try_as<muxc::MenuFlyoutSubItem>())
            {
                sub.Text(Tr(sub.Text()));
                TranslateMenu(sub.Items());
            }
            else if (auto item = i.try_as<muxc::MenuFlyoutItem>()) item.Text(Tr(item.Text()));
        }
    }

    // walks what xaml made, no visual tree needed yet
    void TranslateTree(Object const& e)
    {
        if (!e) return;
        if (auto t = e.try_as<muxc::TextBlock>()) t.Text(Tr(t.Text()));
        else if (auto p = e.try_as<muxc::Panel>()) for (auto const& c : p.Children()) TranslateTree(c);
        else if (auto box = e.try_as<muxc::ComboBox>())
        {
            for (auto const& i : box.Items())
                if (auto item = i.try_as<muxc::ComboBoxItem>()) item.Content(winrt::box_value(Tr(winrt::unbox_value_or<winrt::hstring>(item.Content(), L""))));
        }
        else if (auto b = e.try_as<muxc::Button>())
        {
            TranslateTree(b.Content());
            if (auto m = b.Flyout().try_as<muxc::MenuFlyout>()) TranslateMenu(m.Items());
        }
    }
}
