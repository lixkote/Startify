#include "pch.h"
#include "Core.h"
#include "Host.h"
#include "Model.h"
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

    void SettingsPage::InitializeComponent()
    {
        SettingsPageT::InitializeComponent();
        st::TranslateTree(Cards());
        st::TranslateTree(HideHeader());
        HideSearch().PlaceholderText(st::Tr(L"Search"));
        GifButton().Content(box_value(st::Tr(L"Add GIF or picture")));
        // every switch has its key in Tag
        for (auto const& card : Cards().Children())
        {
            auto g = card.try_as<Controls::Grid>();
            if (!g) continue;
            for (auto const& c : g.Children())
            {
                auto t = c.try_as<Controls::ToggleSwitch>();
                if (!t) continue;
                std::wstring key(unbox_value<hstring>(t.Tag()));
                t.IsOn(Config::Get().Flag(key));
                Automation::AutomationProperties::SetName(t, g.Children().GetAt(0).as<Controls::TextBlock>().Text());
                t.Toggled([key](Object const& s, auto&&) { Save(key, s.as<Controls::ToggleSwitch>().IsOn() ? L"true" : L"false"); });
            }
        }
        for (auto [box, key] : { std::pair{ HoverBox(), L"HoverEffect" }, std::pair{ ColorsBox(), L"RainbowColors" }, std::pair{ AppListBox(), L"AppList" } })
        {
            std::wstring now = box == AppListBox() ? Config::Get().AppList() : Config::Get().Text(key);
            for (auto const& i : box.Items())
                if (st::Same(unbox_value<hstring>(i.as<FrameworkElement>().Tag()), now)) box.SelectedItem(i);
            box.SelectionChanged([key = std::wstring(key)](Object const& s, auto&&)
            {
                auto i = s.as<Controls::ComboBox>().SelectedItem().try_as<FrameworkElement>();
                if (i) Save(key, std::wstring(unbox_value<hstring>(i.Tag())));
            });
        }
    }
}
