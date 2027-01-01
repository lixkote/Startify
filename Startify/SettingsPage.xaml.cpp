#include "pch.h"
#include "Core.h"
#include "Host.h"
#include "Model.h"
#include "Panels.h"
#include "SettingsPage.xaml.h"
#if __has_include("SettingsPage.g.cpp")
#include "SettingsPage.g.cpp"
#endif

using namespace mux;
using st::Config;

namespace winrt::Startify::implementation
{
    static void Autostart(bool on)
    {
        const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, key, L"Startify"); return; }
        std::wstring cmd = L"\"" + (st::ExeFolder() / L"Startify.exe").wstring() + L"\" --background";
        RegSetKeyValueW(HKEY_CURRENT_USER, key, L"Startify", REG_SZ, cmd.c_str(), (DWORD)(cmd.size() + 1) * 2);
    }

    static void Save(std::wstring const& key, std::wstring const& value)
    {
        Config::Get().Set({ { key, value } });
        if (key == L"RunAtStartup") Autostart(value == L"true");
        st::Host::Get().SettingsChanged();
    }

    // w10 is more than sizes. what it switches comes back when you pick something else
    static void PickTheme(std::wstring const& to)
    {
        static const std::pair<const wchar_t*, const wchar_t*> win10[] =
        {
            { L"RoundCorners", L"false" }, { L"DockedDesign", L"true" }, { L"HoverEffect", L"None" },
        };
        auto& c = Config::Get();
        bool was = st::Same(c.Text(L"Theme"), L"Windows10"), is = st::Same(to, L"Windows10");
        std::vector<std::pair<std::wstring, std::wstring>> changes{ { L"Theme", to } };
        if (is && !was)
        {
            std::wstring before;
            for (auto& [k, v] : win10)
            {
                before += std::wstring(k) + L":" + c.Text(k) + L"|";
                changes.emplace_back(k, v);
            }
            changes.emplace_back(L"BeforeWindows10", before);
        }
        else if (was && !is)
        {
            std::wstringstream in(c.Text(L"BeforeWindows10"));
            for (std::wstring one; std::getline(in, one, L'|');)
                if (size_t at = one.find(L':'); at != std::wstring::npos) changes.emplace_back(one.substr(0, at), one.substr(at + 1));
        }
        c.Set(changes);
        st::Host::Get().SettingsChanged();
    }

    void SettingsPage::ClearSlider_ValueChanged(Object const&, Controls::Primitives::RangeBaseValueChangedEventArgs const& e)
    {
        ClearText().Text(to_hstring((int)std::lround(e.NewValue())) + L"%");
        if (!clearTimer)
        {
            // dragging sends a lot of these, one save after it is enough
            clearTimer = DispatcherTimer();
            clearTimer.Interval(std::chrono::milliseconds(120));
            clearTimer.Tick([this](auto&&, auto&&)
            {
                clearTimer.Stop();
                auto v = std::to_wstring((int)std::lround(ClearSlider().Value()));
                if (v != Config::Get().Text(L"TileTransparency")) Save(L"TileTransparency", v);
            });
        }
        clearTimer.Stop();
        clearTimer.Start();
    }

    void SettingsPage::ColorButton_Click(Object const&, RoutedEventArgs const&)
    {
        auto now = std::make_shared<Windows::UI::Color>(st::g_options.custom);
        st::PickColor(ColorButton(), *now, [now, sample = ColorSample()](Windows::UI::Color c)
        {
            *now = c;
            sample.Background(Media::SolidColorBrush(c));
        }, [now] { Save(L"CustomTileColor", st::ColorText(*now)); });
    }

    void SettingsPage::HideCard_Expanding(Controls::Expander const&, Controls::ExpanderExpandingEventArgs const&)
    {
        HideSearch().Text(L"");
        HideList().Children().Clear();
        auto hidden = Config::Get().Hidden();
        auto add = [&](st::AppPtr const& a, bool inside)
        {
            Controls::CheckBox b;
            std::wstring id = st::Lower(a->Id());
            b.Content(box_value(hstring(a->title)));
            b.Tag(box_value(hstring(st::Lower(a->title))));
            b.Margin({ inside ? 28.0 : 0.0, 0, 0, 0 });
            b.IsChecked(hidden.contains(id));
            b.Click([id](Object const& s, auto&&)
            {
                // read it fresh, ids of uninstalled apps can stay there
                auto now = Config::Get().Hidden();
                if (s.as<Controls::CheckBox>().IsChecked().Value()) now.insert(id);
                else now.erase(id);
                std::wstring all;
                for (auto& i : now) all += (all.empty() ? L"" : L"|") + i;
                Save(L"HiddenApps", all);
            });
            HideList().Children().Append(b);
        };
        for (auto& a : st::Host::Get().Apps())
        {
            add(a, false);
            for (auto& c : a->children) add(c, true);
        }
    }

    void SettingsPage::HideSearch_TextChanged(Object const&, Controls::TextChangedEventArgs const&)
    {
        std::wstring what = st::Lower(HideSearch().Text());
        for (auto const& c : HideList().Children())
            c.Visibility(std::wstring_view(unbox_value<hstring>(c.as<FrameworkElement>().Tag())).find(what) != std::wstring_view::npos ? Visibility::Visible : Visibility::Collapsed);
    }

    void SettingsPage::AddGif_Click(Object const&, RoutedEventArgs const&)
    {
        com_ptr<IFileOpenDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(d.put())))) return;
        COMDLG_FILTERSPEC kinds{ L"GIF, PNG, JPG...", L"*.gif;*.png;*.apng;*.jpg;*.jpeg;*.jfif;*.webp;*.bmp;*.ico;*.tif;*.tiff;*.heic;*.heif;*.avif;*.jxl" };
        d->SetFileTypes(1, &kinds);
        d->SetTitle(st::Tr(L"Add GIF or picture").c_str());
        com_ptr<IShellItem> picked;
        PWSTR path = nullptr;
        if (d->Show(GetActiveWindow()) != S_OK || FAILED(d->GetResult(picked.put())) || FAILED(picked->GetDisplayName(SIGDN_FILESYSPATH, &path))) return;
        std::wstring file = path;
        CoTaskMemFree(path);
        GifNote().Text(st::Tr(st::Host::Get().AddGif(file) ? L"Does nothing, but damn, it really looks cool! :D" : L"Windows can't open that one"));
    }

    void SettingsPage::Tabs_SelectionChanged(Controls::SelectorBar const& bar, Controls::SelectorBarSelectionChangedEventArgs const&)
    {
        // comes once before the rest of the page exists
        if (!LabView() || !MainView()) return;
        bool lab = bar.SelectedItem() == LabTab();
        LabView().Visibility(lab ? Visibility::Visible : Visibility::Collapsed);
        MainView().Visibility(lab ? Visibility::Collapsed : Visibility::Visible);
    }

    void SettingsPage::InitializeComponent()
    {
        SettingsPageT::InitializeComponent();
        st::TranslateTree(Cards());
        st::TranslateTree(Lab());
        LabTab().Text(st::Tr(L"Experimental features"));
        st::TranslateTree(HideHeader());
        HideSearch().PlaceholderText(st::Tr(L"Search"));
        GifButton().Content(box_value(st::Tr(L"Add GIF or picture")));
        // every switch has its key in Tag
        for (auto const& page : { Cards(), Lab() }) for (auto const& card : page.Children())
        {
            auto g = card.try_as<Controls::Grid>();
            if (!g) continue;
            for (auto const& c : g.Children())
            {
                auto t = c.try_as<Controls::ToggleSwitch>();
                if (!t) continue;
                std::wstring key(unbox_value<hstring>(t.Tag()));
                auto label = g.Children().GetAt(0);
                if (auto two = label.try_as<Controls::StackPanel>()) label = two.Children().GetAt(0);
                Automation::AutomationProperties::SetName(t, label.as<Controls::TextBlock>().Text());
                t.Toggled([this, key](Object const& s, auto&&)
                {
                    bool on = s.as<Controls::ToggleSwitch>().IsOn();
                    if (on == Config::Get().Flag(key)) return;
                    Save(key, on ? L"true" : L"false");
                    Fill();
                });
            }
        }
        Fill();
        for (auto [box, key] : { std::pair{ ThemeBox(), L"Theme" }, std::pair{ TileColorBox(), L"TileColor" }, std::pair{ HoverBox(), L"HoverEffect" }, std::pair{ ColorsBox(), L"RainbowColors" }, std::pair{ AppListBox(), L"AppList" } })
            box.SelectionChanged([this, key = std::wstring(key)](Object const& s, auto&&)
            {
                auto i = s.as<Controls::ComboBox>().SelectedItem().try_as<FrameworkElement>();
                if (!i) return;
                std::wstring now(unbox_value<hstring>(i.Tag()));
                // Fill does this too
                if (st::Same(now, key == L"AppList" ? Config::Get().AppList() : Config::Get().Text(key))) return;
                key == L"Theme" ? PickTheme(now) : Save(key, now);
                Fill();
            });
    }

    // text has no disabled look of its own
    static void Grey(Windows::Foundation::IInspectable const& e, bool on)
    {
        if (auto x = e.try_as<Controls::Expander>())
        {
            if (!on) x.IsExpanded(false);
            x.IsEnabled(on);
            Grey(x.Header(), on);
        }
        else if (auto k = e.try_as<Controls::Control>()) k.IsEnabled(on);
        else if (auto t = e.try_as<Controls::TextBlock>()) t.Opacity(on ? 1 : 0.4);
        else if (auto p = e.try_as<Controls::Panel>()) for (auto const& i : p.Children()) Grey(i, on);
    }

    void SettingsPage::Fill()
    {
        auto& c = Config::Get();
        // without the menu only the switch for it and autostart still do something, the experiments need that one
        bool menu = c.Flag(L"ReplaceStart");
        for (auto const& card : Cards().Children())
            if (card != ReplaceCard() && card != StartupCard() && card != SystemHeader()) Grey(card, menu);
        for (auto const& page : { Cards(), Lab() }) for (auto const& card : page.Children())
            if (auto g = card.try_as<Controls::Grid>())
                for (auto const& e : g.Children())
                    if (auto t = e.try_as<Controls::ToggleSwitch>()) t.IsOn(c.Flag(unbox_value<hstring>(t.Tag())));
        for (auto [box, now] : { std::pair{ ThemeBox(), c.Text(L"Theme") }, std::pair{ TileColorBox(), c.Text(L"TileColor") }, std::pair{ HoverBox(), c.Text(L"HoverEffect") }, std::pair{ ColorsBox(), c.Text(L"RainbowColors") }, std::pair{ AppListBox(), c.AppList() } })
            for (auto const& i : box.Items())
                if (st::Same(unbox_value<hstring>(i.as<FrameworkElement>().Tag()), now)) box.SelectedItem(i);
        bool color = menu && c.Flag(L"ColorTiles"), automatic = color && c.Flag(L"AutoColorTiles");
        AutoColorSwitch().IsEnabled(color);
        DockedSwitch().IsEnabled(c.Flag(L"OldActionCenter"));
        TileColorBox().IsEnabled(automatic);
        SubtleSwitch().IsEnabled(automatic);
        ClearSlider().IsEnabled(automatic);
        ClearSlider().Value(c.Number(L"TileTransparency"));
        ClearText().Text(to_hstring((int)c.Number(L"TileTransparency")) + L"%");
        Automation::AutomationProperties::SetName(ClearSlider(), st::Tr(L"Color transparency"));
        ColorButton().Visibility(automatic && st::Same(c.Text(L"TileColor"), L"Custom") ? Visibility::Visible : Visibility::Collapsed);
        ColorSample().Background(Media::SolidColorBrush(st::ParseColor(c.Text(L"CustomTileColor")).value_or(st::g_options.custom)));
    }
}
