#include "pch.h"
#include "Core.h"
#include "Apps.h"
#include "TileControl.xaml.h"
#include "StartMenu.xaml.h"
#include "Hover.h"
#if __has_include("TileControl.g.cpp")
#include "TileControl.g.cpp"
#endif

using namespace mux;
using st::TileSize;

namespace winrt::Startify::implementation
{
    void TileControl::InitializeComponent()
    {
        TileControlT::InitializeComponent();
        st::TranslateMenu(TileMenu().Items());
        TileMenu().SystemBackdrop(st::FlyoutBackdrop());
        live = make_self<st::LiveView>();
        LiveHost().Children().Append(live.as<UIElement>());
        live->pageShown = [this](bool showName, bool onImage)
        {
            Logo().Visibility(Visibility::Collapsed);
            Caption().Visibility(showName && tile->size != TileSize::Small ? Visibility::Visible : Visibility::Collapsed);
            if (onImage) Caption().Foreground(Media::SolidColorBrush({ 255, 255, 255, 255 }));
            else Caption().ClearValue(Controls::TextBlock::ForegroundProperty());
        };

        fx = st::hover::MakeFx(*this);
        PointerEntered([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            over = true;
            st::hover::Enter(*this, e.GetCurrentPoint(*this).Position());
        });
        PointerMoved([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            auto m = StartMenu::Current();
            if (!m) return;
            m->DragMoved(e);
            if (!m->Dragging()) st::hover::Move(*this, e.GetCurrentPoint(*this).Position());
        });
        PointerExited([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            over = false;
            st::hover::Leave(*this, e.GetCurrentPoint(*this).Position());
        });

        // the button marks these as handled
        AddHandler(UIElement::PointerPressedEvent(), box_value(Input::PointerEventHandler([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            swallow = false;
            if (!e.GetCurrentPoint(*this).Properties().IsLeftButtonPressed()) return;
            if (pressed != true) { pressed = true; st::hover::Press(*this, true); }
            if (auto m = StartMenu::Current()) m->DragPressed(*this, tile, nullptr, e);
        })), true);
        AddHandler(UIElement::PointerReleasedEvent(), box_value(Input::PointerEventHandler([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (pressed != false) { pressed = false; st::hover::Press(*this, false); }
            if (auto m = StartMenu::Current()) m->DragReleased(e);
        })), true);
        AddHandler(UIElement::PointerCaptureLostEvent(), box_value(Input::PointerEventHandler([this](auto&&, auto&&)
        {
            if (pressed != false) { pressed = false; st::hover::Press(*this, false); }
            if (auto m = StartMenu::Current()) m->DragLost();
        })), true);
    }

    void TileControl::Attach(st::TilePtr const& t)
    {
        tile = t;
        Caption().Text(t->name);
        Automation::AutomationProperties::SetName(Plate(), t->name);
        if (!t->gif.empty())
        {
            GifHost().Visibility(Visibility::Visible);
            Logo().Visibility(Visibility::Collapsed);
        }
        RefreshSize();
        RefreshLive();
        Dress();
    }

    void TileControl::Dress()
    {
        double r = st::g_options.Radius(), in = std::max(0.0, r - 1), thin = st::g_options.Win10() ? 0 : 1;
        mux::CornerRadius all{ r, r, r, r }, inside{ in, in, in, in };
        Plate().Style(st::g_options.Win10() ? st::ThemeStyle(L"TileButton") : Application::Current().Resources().Lookup(box_value(L"DefaultButtonStyle")).as<mux::Style>());
        Plate().CornerRadius(all);
        for (auto const& b : { Paint(), Shine(), Edge() }) b.CornerRadius(all);
        for (auto const& g : { GifHost(), LiveHost() })
        {
            g.CornerRadius(inside);
            g.Margin({ thin, thin, thin, thin });
        }
        Badge().CornerRadius(st::g_options.round ? mux::CornerRadius{ 8, 8, 8, 8 } : mux::CornerRadius{});
        Caption().Margin(st::g_skin.caption);
        st::DressMenu(TileMenu());
        Repaint();
    }

    void TileControl::Repaint()
    {
        auto c = st::PaintOf(*tile);
        painted = c.has_value();
        // w10 tiles have no frame at all
        Thickness none{}, line = st::g_options.Win10() ? none : Thickness{ 1, 1, 1, 1 };
        Plate().BorderThickness(painted ? none : line);
        Paint().BorderThickness(painted ? line : none);
        if (!painted)
        {
            Paint().Background(nullptr);
            Plate().ClearValue(Controls::Control::BackgroundProperty());
            Face().RequestedTheme(ElementTheme::Default);
            return;
        }
        Paint().Background(Media::SolidColorBrush(*c));
        Plate().Background(Media::SolidColorBrush({ 0, 0, 0, 0 }));
        // white text like in w10, dark only when you couldnt read it. the menu shows through clear ones
        double a = c->A / 255.0, under = ActualTheme() == ElementTheme::Light ? 0xF3 : 0x20;
        bool bright = (c->R * 0.299 + c->G * 0.587 + c->B * 0.114) * a + under * (1 - a) > 175;
        Face().RequestedTheme(bright ? ElementTheme::Light : ElementTheme::Dark);

        // the stock frame is made for the gray plate and shines on a color. same difference as there: 4% on top, 1.5% around
        Media::LinearGradientBrush frame;
        frame.MappingMode(Media::BrushMappingMode::Absolute);
        frame.StartPoint({ 0, 0 });
        frame.EndPoint({ 0, 3 });
        BYTE v = bright ? 0 : 255;
        for (auto [at, alpha] : { std::pair{ 0.33, (BYTE)10 }, std::pair{ 1.0, (BYTE)4 } })
        {
            Media::GradientStop s;
            s.Offset(at);
            s.Color({ alpha, v, v, v });
            frame.GradientStops().Append(s);
        }
        Paint().BorderBrush(frame);
    }

    void TileControl::Color_Click(Object const&, RoutedEventArgs const&)
    {
        auto set = [me = get_strong()](std::wstring const& v) { me->tile->background = v; me->Repaint(); };
        auto now = st::PaintOf(*tile).value_or(st::g_options.paint);
        st::PickColor(*this, now, [set](Windows::UI::Color c) { set(st::ColorText(c)); },
            [] { if (auto m = StartMenu::Current()) m->TilesChanged(); },
            { { st::Tr(L"Default"), [set] { set(L""); } }, { st::Tr(L"No color"), [set] { set(L"none"); } } });
    }

    void TileControl::LoadGif()
    {
        auto file = st::TileStore::GifFile(tile->gif);
        gif = Media::Imaging::BitmapImage();
        gif.AutoPlay(false);
        // photos get decoded right at the size they need, xaml scaling makes them crusty
        UINT w = 0, h = 0;
        if (file.extension() != L".gif" && st::PictureSize(file, w, h))
        {
            double need = std::max(Width(), Height()) * GetDpiForSystem() / 96.0;
            if (std::min(w, h) > need) gif.DecodePixelWidth((int)std::ceil(w * need / std::min(w, h)));
        }
        gif.ImageOpened([weak = get_weak()](auto&&, auto&&) { if (auto me = weak.get()) me->PlayGif(); });
        gif.UriSource(wf::Uri(file.wstring()));
        GifPicture().Source(gif);
    }

    // only while someone can see it
    void TileControl::PlayGif()
    {
        if (!gif || !gif.IsAnimatedBitmap()) return;
        if (playing) gif.Play();
        else gif.Stop();
    }

    void TileControl::RefreshIcon()
    {
        if (gif) return;
        TileSize size = tile->size;
        int dips = size == TileSize::Small ? 24 : size == TileSize::Large ? 48 : 32;
        Logo().Width(dips);
        Logo().Height(dips);
        std::wstring id = !tile->aumid.empty() ? L"shell:AppsFolder\\" + tile->aumid : tile->path;
        st::WantIcon(id, dips, [weak = get_weak(), size](Media::ImageSource const& i)
        {
            auto me = weak.get();
            if (!me || me->tile->size != size) return;
            me->Logo().Source(i);
            // the color may come from the icon
            me->Repaint();
        });
    }

    void TileControl::RefreshSize()
    {
        Width(st::WidthOf(tile->size));
        Height(st::HeightOf(tile->size));
        if (!tile->gif.empty()) LoadGif();
        RefreshIcon();
        Caption().Visibility(tile->size == TileSize::Small || gif ? Visibility::Collapsed : Visibility::Visible);
    }

    void TileControl::RefreshLive()
    {
        if (gif) return;
        // small ones never had live content in w10, just the icon and the badge
        bool on = st::g_options.live && tile->live && tile->size != TileSize::Small;
        if (!live->Show(on ? tile->content : std::vector<st::TileContent>{}, tile->size))
        {
            Logo().Visibility(Visibility::Visible);
            Caption().ClearValue(Controls::TextBlock::ForegroundProperty());
            Caption().Visibility(tile->size == TileSize::Small ? Visibility::Collapsed : Visibility::Visible);
        }
        RefreshBadge();
    }

    void TileControl::PlayLive(bool on)
    {
        live->Play(on);
        playing = st::g_options.visible;
        PlayGif();
    }

    static hstring BadgeGlyph(std::wstring const& name)
    {
        std::wstring n = st::Lower(name);
        if (n == L"alert" || n == L"attention" || n == L"error") return L"\uE783";
        if (n == L"newmessage") return L"\uE715";
        if (n == L"playing") return L"\uE768";
        if (n == L"paused") return L"\uE769";
        if (n == L"alarm") return L"\uE7ED";
        if (n == L"available" || n == L"activity") return L"\uE73E";
        if (n == L"away" || n == L"busy" || n == L"unavailable") return L"\uE738";
        return L"\uEA8F";
    }

    void TileControl::RefreshBadge()
    {
        bool on = st::g_options.live && tile->live && !tile->badge.empty();
        Badge().Visibility(on ? Visibility::Visible : Visibility::Collapsed);
        if (!on) return;
        bool number = iswdigit(tile->badge[0]);
        BadgeText().Text(!number ? BadgeGlyph(tile->badge) : _wtoi(tile->badge.c_str()) > 99 ? hstring(L"99+") : hstring(tile->badge));
        BadgeText().FontFamily(Media::FontFamily(number ? L"Segoe UI Variable Text" : L"Segoe Fluent Icons"));
    }

    void TileControl::Plate_Click(Object const&, RoutedEventArgs const&)
    {
        // button still fires click after a drag
        if (swallow) { swallow = false; return; }
        if (gif)
        {
            // from the top
            if (gif.IsAnimatedBitmap()) { gif.Stop(); gif.Play(); }
            return;
        }
        if (auto m = StartMenu::Current()) m->Launch(tile->path, tile->aumid, false);
    }

    void TileControl::TileMenu_Opening(Object const&, Object const&)
    {
        Controls::ToggleMenuFlyoutItem sizes[] = { SizeSmall(), SizeMedium(), SizeWide(), SizeLarge() };
        for (int i = 0; i < 4; i++) sizes[i].IsChecked(i == (int)tile->size);
        if (!gif) if (auto m = StartMenu::Current()) m->FillMore(tile->path, tile->family, tile->aumid, TaskbarItem(), TaskbarIcon(), AdminItem(), LocationItem(), AppSettingsItem(), ReviewItem());
        auto packaged = tile->Packaged() ? Visibility::Visible : Visibility::Collapsed;
        LiveToggle().Text(st::Tr(tile->live ? L"Turn Live Tile off" : L"Turn Live Tile on"));
        // only when the app really put something on the tile, or it was turned off here
        LiveToggle().Visibility(tile->Packaged() && (!tile->live || !tile->content.empty() || !tile->badge.empty()) ? Visibility::Visible : Visibility::Collapsed);
        SizeWide().Visibility(gif ? Visibility::Visible : packaged);
        SizeLarge().Visibility(gif ? Visibility::Visible : packaged);
        ColorItem().Visibility(!gif && st::g_options.coloring ? Visibility::Visible : Visibility::Collapsed);
        MoreItem().Visibility(gif ? Visibility::Collapsed : Visibility::Visible);
        UninstallItem().Visibility(gif ? Visibility::Collapsed : Visibility::Visible);
    }

    void TileControl::Size_Click(Object const& sender, RoutedEventArgs const&)
    {
        TileSize s = sender == SizeSmall() ? TileSize::Small : sender == SizeWide() ? TileSize::Wide : sender == SizeLarge() ? TileSize::Large : TileSize::Medium;
        if (s == tile->size) return;
        tile->size = s;
        RefreshSize();
        RefreshLive();
        if (auto m = StartMenu::Current()) m->TilesChanged();
    }

    void TileControl::LiveToggle_Click(Object const&, RoutedEventArgs const&)
    {
        tile->live = !tile->live;
        RefreshLive();
        if (auto m = StartMenu::Current()) m->TilesChanged();
    }

    void TileControl::Unpin_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->Unpin(tile); }
    void TileControl::Admin_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->Launch(tile->path, tile->aumid, true); }
    void TileControl::Location_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->ShowLocation(tile->path); }
    void TileControl::Taskbar_Click(Object const&, RoutedEventArgs const&) { st::ToggleTaskbar(tile->path, tile->aumid); }
    void TileControl::Review_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->OpenPlace(L"ms-windows-store://review/?PFN=" + tile->family); }
    void TileControl::AppSettings_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->OpenPlace(L"ms-settings:appsfeatures"); }
    void TileControl::Uninstall_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->Uninstall(tile->name, tile->family, *this); }
}
