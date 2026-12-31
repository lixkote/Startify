#include "pch.h"
#define SECURITY_WIN32
#include <security.h>
#include "StartMenu.xaml.h"
#include "Host.h"
#include "Hover.h"
#if __has_include("StartMenu.g.cpp")
#include "StartMenu.g.cpp"
#endif
#pragma comment(lib, "Secur32.lib")
#pragma comment(lib, "PowrProf.lib")

using namespace mux;
using st::Host;

namespace winrt::Startify::implementation
{
    void StartMenu::InitializeComponent()
    {
        StartMenuT::InitializeComponent();
        current = this;
        st::g_options.Load();
        look = st::Look::Read();

        st::TranslateTree(Rail());
        st::TranslateMenu(RootMenu().Items());
        st::TranslateMenu(AppMenu().Items());
        for (auto const& m : { RootMenu(), AppMenu(), UserMenu(), PowerMenu() }) m.SystemBackdrop(st::FlyoutBackdrop());
        for (auto const& b : RailItems().Children())
        {
            auto text = b.as<Controls::Button>().Content().as<Controls::StackPanel>().Children().GetAt(1).as<Controls::TextBlock>().Text();
            Controls::ToolTipService::SetToolTip(b, box_value(text));
            Automation::AutomationProperties::SetName(b, text);
        }
        Automation::AutomationProperties::SetName(HamburgerButton(), st::Tr(L"Expand"));
        for (auto const& [b, name] : { std::pair{ TilesViewItem(), L"Pinned tiles" }, std::pair{ AppsViewItem(), L"All apps" }, std::pair{ TilesTab(), L"Pinned tiles" }, std::pair{ AppsTab(), L"All apps" } })
        {
            b.Content(box_value(st::Tr(name)));
            Controls::ToolTipService::SetToolTip(b, box_value(st::Tr(name)));
            Automation::AutomationProperties::SetName(b, st::Tr(name));
        }
        // likes to open by itself when it loads
        Views().PaneOpening([this](auto&&, auto&&)
        {
            if (!railOpen) DispatcherQueue().TryEnqueue([this] { Views().IsPaneOpen(railOpen); });
        });
        Views().Loaded([this](auto&&, auto&&) { Views().IsPaneOpen(railOpen); });
        LoadUser();

        acrylic = make_self<st::MenuAcrylic>();
        Acrylic().SystemBackdrop(acrylic.as<Media::SystemBackdrop>());
        rows = single_threaded_observable_vector<Object>();
        AppList().ItemsSource(rows);
        board = make_self<st::GroupsPanel>();
        GroupsHost().Child(board.as<UIElement>());
        dragTimer.Interval(std::chrono::milliseconds(15));
        dragTimer.Tick([this](auto&&, auto&&) { DragScroll(); });

        HookGrip(TopGrip(), false, true);
        HookGrip(RightGrip(), true, false);
        HookGrip(CornerGrip(), true, true);

        PreviewKeyDown([this](auto&&, Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() != Windows::System::VirtualKey::Escape || e.OriginalSource().try_as<Controls::TextBox>()) return;
            e.Handled(true);
            if (LetterArea().Visibility() == Visibility::Visible) ShowLetters(false);
            else Host::Get().Close(false);
        });
        // start typing -> windows search, like the real one
        CharacterReceived([](auto&&, Input::CharacterReceivedRoutedEventArgs const& e)
        {
            if (e.OriginalSource().try_as<Controls::TextBox>() || e.Character() <= L' ') return;
            e.Handled(true);
            Host::Get().Search(e.Character());
        });

        surface = std::make_shared<st::Surface>(SurfacePanel(), BoardFade(), GroupsHost());
        surface->lively = [this]
        {
            for (auto& [k, t] : tiles) if (t->Animated()) return true;
            return false;
        };
        surface->tiles = [this](std::vector<wf::Rect>& out, std::vector<Windows::UI::Color>& colors)
        {
            for (auto t : AllTiles())
            {
                if (t->ActualWidth() <= 0) continue;
                out.push_back(t->TransformToVisual(SurfacePanel()).TransformBounds({ 0, 0, (float)t->ActualWidth(), (float)t->ActualHeight() }));
                colors.push_back(st::hover::Tint(*t));
            }
        };
        TilesArea().PointerMoved([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (dragging || resizing) return;
            st::hover::Board(AllTiles(), GroupsHost(), e.GetCurrentPoint(GroupsHost()).Position());
            auto p = e.GetCurrentPoint(SurfacePanel()).Position();
            surface->Move(p);
            if (st::hover::SurfaceMode() != st::Surface::Mode::Glass) return;
            for (auto t : AllTiles())
                if (t->IsPointerOver()) surface->Hover(t->TransformToVisual(SurfacePanel()).TransformBounds({ 0, 0, (float)t->Width(), (float)t->Height() }));
        });
        TilesArea().AddHandler(UIElement::PointerPressedEvent(), box_value(Input::PointerEventHandler([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (e.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed()) surface->Press(e.GetCurrentPoint(SurfacePanel()).Position());
        })), true);
        TilesArea().AddHandler(UIElement::PointerReleasedEvent(), box_value(Input::PointerEventHandler([this](auto&&, auto&&) { surface->Release(); })), true);
        TilesArea().PointerExited([this](auto&&, auto&&)
        {
            st::hover::BoardLeave(AllTiles());
            surface->Leave();
        });
        Body().AddHandler(UIElement::PointerPressedEvent(), box_value(Input::PointerEventHandler([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            for (auto& g : groups) g->Clicked(e.OriginalSource().try_as<DependencyObject>());
        })), true);
        // clicking anywhere else folds the bar back
        Body().Tapped([this](auto&&, Input::TappedRoutedEventArgs const& e)
        {
            if (railOpen && e.GetPosition(Rail()).X > Rail().ActualWidth()) OpenRail(false);
        });

        liveTimer.Interval(std::chrono::seconds(30));
        liveTimer.Tick([this](auto&&, auto&&) { RefreshLive(); });

        usage.Load();
        store.Load();
        RebuildTiles();
        ApplySettings();
        ApplyLook(look);
        ReloadApps();
    }

    // ---- look

    void StartMenu::ApplyLook(st::Look const& l)
    {
        look = l;
        st::g_options.accent = Windows::UI::ViewManagement::UISettings().GetColorValue(l.light && !l.accent ? Windows::UI::ViewManagement::UIColorType::Accent : Windows::UI::ViewManagement::UIColorType::AccentLight2);
        st::g_options.paint = Windows::UI::ViewManagement::UISettings().GetColorValue(Windows::UI::ViewManagement::UIColorType::Accent);
        // accent is always dark enough for white text
        RequestedTheme(l.light && !l.accent ? ElementTheme::Light : ElementTheme::Dark);
        st::FlyoutAcrylic::light = l.light && !l.accent;
        acrylic->Tint(l.light, l.accent, l.accentDark, st::g_options.Win10());
        Acrylic().Visibility(l.transparency ? Visibility::Visible : Visibility::Collapsed);
        Solid().Visibility(l.transparency ? Visibility::Collapsed : Visibility::Visible);
        Windows::UI::Color c = l.accent ? l.accentDark : l.light ? Windows::UI::Color{ 255, 0xEE, 0xEE, 0xEE } : st::g_options.Win10() ? Windows::UI::Color{ 255, 0x1F, 0x1F, 0x1F } : Windows::UI::Color{ 255, 0x1C, 0x1C, 0x1C };
        Solid().Background(Media::SolidColorBrush(c));
        if (railOpen) OpenRail(true);
        // a bit stronger layer over the accent, like w11
        if (l.accent) Overlay().Background(Media::SolidColorBrush({ 0x0F, 255, 255, 255 }));
        else Overlay().Background(Application::Current().Resources().Lookup(box_value(hstring(l.light ? L"OverlayLight" : L"OverlayDark"))).as<Media::Brush>());
        // menus and painted tiles remember the old colors
        DressMenus();
        for (auto& [k, t] : tiles) t->Dress();
        for (auto& g : groups) g->Dress();
        if (st::g_options.Win10()) BuildRows();
    }

    void StartMenu::DressMenus()
    {
        for (auto const& m : { RootMenu(), AppMenu(), UserMenu(), PowerMenu() }) st::DressMenu(m);
    }

    // everything a theme changes and doesnt read by itself
    void StartMenu::Dress()
    {
        std::wstring now = st::g_options.theme + (st::g_options.round ? L"" : L" square") + (bottomBar ? L" bar" : L"");
        if (now == dressed) return;
        bool first = dressed.empty();
        dressed = now;
        auto& s = st::g_skin;
        bool w10 = st::g_options.Win10(), round = st::g_options.round;
        if (w10) FontFamily(Media::FontFamily(s.font));
        else ClearValue(Controls::Control::FontFamilyProperty());

        // rows get made again with the new style
        mux::Style row(xaml_typename<Controls::ListViewItem>());
        row.BasedOn(st::ThemeStyle(L"AppRow"));
        double bend = round ? 4 : 0;
        row.Setters().Append(Setter(Controls::Control::CornerRadiusProperty(), box_value(mux::CornerRadius{ bend, bend, bend, bend })));
        AppList().ItemContainerStyle(row);

        auto button = [&](Controls::Button const& b)
        {
            b.Style(st::ThemeStyle(L"RailButton"));
            b.Height(s.barButton);
            // the bottom ones are packed tighter, full plates would overlap
            b.Padding(bottomBar ? Thickness{ 5, 5, 5, 5 } : s.barPlate);
            b.CornerRadius(round ? mux::CornerRadius{ 5, 5, 5, 5 } : mux::CornerRadius{});
            auto parts = b.Content().as<Controls::StackPanel>().Children();
            parts.GetAt(0).as<FrameworkElement>().Width(s.barIcon);
            if (auto i = parts.GetAt(0).try_as<Controls::FontIcon>())
            {
                if (w10) i.FontFamily(Media::FontFamily(L"Segoe MDL2 Assets"));
                else i.ClearValue(Controls::FontIcon::FontFamilyProperty());
            }
            auto text = parts.GetAt(1).as<Controls::TextBlock>();
            text.FontFamily(Media::FontFamily(s.barFont));
            // the icon can be narrower than the bar, the text still has to start behind it
            text.Margin({ 48 - s.barIcon, 0, bottomBar && b == UserButton() ? 14.0 : 0.0, 0 });
        };
        button(HamburgerButton());
        // the bottom bar keeps the user somewhere else
        button(UserButton());
        for (auto const& b : RailItems().Children()) if (b != UserButton()) button(b.as<Controls::Button>());
        RailTop().Margin({ 0, s.barTop, 0, 0 });
        for (auto const& i : { TilesViewItem(), AppsViewItem(), TilesTab(), AppsTab() })
        {
            if (round) i.ClearValue(Controls::Control::CornerRadiusProperty());
            else i.CornerRadius(mux::CornerRadius{});
        }
        GroupsHost().Padding({ 8, s.top, 8, 16 });

        // sizes of the tiles too
        for (auto& [k, t] : tiles) t->RefreshSize();
        for (auto& g : groups) g->panel->InvalidateMeasure();
        board->InvalidateMeasure();
        if (!first) ApplyLook(look);
    }

    void StartMenu::ApplySettings()
    {
        auto& c = st::Config::Get();
        int cells = st::g_options.cells;
        st::g_options.Load();
        docked = c.Flag(L"DockedDesign");
        ApplyBar();
        Dress();
        PickView();
        columns = std::max(1, (int)c.Number(L"MenuColumns"));
        height = c.Number(L"MenuHeight");

        const std::pair<const wchar_t*, UIElement> buttons[] =
        {
            { L"ShowSettingsButton", SettingsButton() },
            { L"ShowControlPanelButton", ControlPanelButton() },
            { L"ShowExplorerButton", ExplorerButton() },
            { L"ShowDocumentsButton", DocumentsButton() },
            { L"ShowDownloadsButton", DownloadsButton() },
            { L"ShowMusicButton", MusicButton() },
            { L"ShowPicturesButton", PicturesButton() },
            { L"ShowMoviesButton", MoviesButton() },
            { L"ShowNetworkButton", NetworkButton() },
            { L"ShowPersonalFolderButton", PersonalFolderButton() },
        };
        barButtons = 1;     // power is always there
        for (auto& [key, b] : buttons)
        {
            bool on = c.Flag(key);
            b.Visibility(on ? Visibility::Visible : Visibility::Collapsed);
            barButtons += on;
        }

        surface->Use(st::hover::SurfaceMode());
        for (auto& [k, t] : tiles)
        {
            st::hover::Reset(*t);
            t->RefreshLive();
            t->Repaint();
        }
        if (cells != st::g_options.cells) for (auto& g : groups) g->panel->InvalidateMeasure();
        BuildRows();
    }

    // same buttons, only laid out the other way. the user goes to the left, the rest to the right
    void StartMenu::ApplyBar()
    {
        bool on = st::Config::Get().Flag(L"BottomBar");
        if (on == bottomBar) return;
        FoldRail();
        bottomBar = on;
        RailTop().Visibility(on ? Visibility::Collapsed : Visibility::Visible);
        Rail().Width(on ? std::numeric_limits<double>::quiet_NaN() : 48);
        Rail().Height(on ? BarHeight : std::numeric_limits<double>::quiet_NaN());
        Rail().HorizontalAlignment(on ? HorizontalAlignment::Stretch : HorizontalAlignment::Left);
        Rail().VerticalAlignment(on ? VerticalAlignment::Bottom : VerticalAlignment::Stretch);
        RailItems().Orientation(on ? Controls::Orientation::Horizontal : Controls::Orientation::Vertical);
        RailItems().HorizontalAlignment(on ? HorizontalAlignment::Right : HorizontalAlignment::Stretch);
        RailItems().VerticalAlignment(on ? VerticalAlignment::Center : VerticalAlignment::Bottom);
        RailItems().Margin({ 0, 0, on ? 8.0 : 0.0, 0 });

        auto from = on ? RailItems().Children() : Rail().Children(), to = on ? Rail().Children() : RailItems().Children();
        uint32_t at;
        if (from.IndexOf(UserButton(), at)) from.RemoveAt(at);
        to.InsertAt(0, UserButton());
        UserButton().HorizontalAlignment(on ? HorizontalAlignment::Left : HorizontalAlignment::Stretch);
        UserButton().VerticalAlignment(on ? VerticalAlignment::Center : VerticalAlignment::Stretch);
        UserButton().Margin({ on ? 4.0 : 0.0, 0, 0, 0 });
        UserPicture().Width(on ? 32 : 20);
        UserPicture().Height(on ? 32 : 20);
        UserNameText().Margin({ 0, 0, on ? 14.0 : 0.0, 0 });
        UserNameText().FontSize(on ? 12 : 14);
        if (!on)
        {
            UserNameText().Visibility(Visibility::Visible);
            UserNameText().MaxWidth(std::numeric_limits<double>::infinity());
        }
        // the texts next to the icons get cut off by the width
        for (auto const& b : RailItems().Children())
        {
            auto e = b.as<FrameworkElement>();
            if (e == UserButton()) continue;
            e.Width(on ? 48 : std::numeric_limits<double>::quiet_NaN());
            // 40 apart like in w11, the plates still dont touch
            e.Margin({ on ? -4.0 : 0.0, 0, on ? -4.0 : 0.0, 0 });
        }

        // lighter part on top with a line under it
        Overlay().Margin(on ? Thickness{ 0, 0, 0, BarHeight } : Thickness{ 48, 0, 0, 0 });
        Overlay().BorderThickness(on ? Thickness{ 0, 0, 0, 1 } : Thickness{ 1, 0, 0, 0 });
    }

    void StartMenu::PickView()
    {
        auto& c = st::Config::Get();
        auto list = c.AppList();
        bool on = c.Flag(L"DisplayTiles");
        views = on && st::Same(list, L"Hidden");
        if (!views) appsView = false;
        showTiles = views ? !appsView : on;
        showList = views ? appsView : !on || st::Same(list, L"Visible");
        Views().Visibility(views && !bottomBar ? Visibility::Visible : Visibility::Collapsed);
        Tabs().Visibility(views && bottomBar ? Visibility::Visible : Visibility::Collapsed);
        ListArea().Visibility(showList ? Visibility::Visible : Visibility::Collapsed);
        Views().SelectedItem(appsView ? AppsViewItem() : TilesViewItem());
        Tabs().SelectedItem(appsView ? AppsTab() : TilesTab());
    }

    void StartMenu::Views_ItemInvoked(Controls::NavigationView const&, Controls::NavigationViewItemInvokedEventArgs const&) { OpenRail(false); }

    void StartMenu::Views_SelectionChanged(Controls::NavigationView const&, Controls::NavigationViewSelectionChangedEventArgs const& e)
    {
        // only the visible one counts, the other just follows
        if (auto i = e.SelectedItem().try_as<FrameworkElement>(); i && views) SwitchView(unbox_value_or<hstring>(i.Tag(), L"") == L"apps");
    }

    void StartMenu::SwitchView(bool toApps)
    {
        if (toApps == appsView) return;
        double width = MenuRoot().ActualWidth(), left = MenuRoot().Margin().Left + MenuMove().X();
        if (widthAnimation) widthAnimation.Stop();
        appsView = toApps;
        CancelDrag();
        surface->Stop();
        ShowLetters(false);
        PickView();
        Host::Get().Place();
        if (!st::g_options.animations) return;
        AnimateWidth(width, left);
        auto what = toApps ? AppList().as<UIElement>() : BoardFade().as<UIElement>();
        auto v = Hosting::ElementCompositionPreview::GetElementVisual(what);
        Hosting::ElementCompositionPreview::SetIsTranslationEnabled(what, true);
        auto c = v.Compositor();
        auto o = c.CreateScalarKeyFrameAnimation();
        o.InsertKeyFrame(0, 0);
        o.InsertKeyFrame(1, 1);
        o.Duration(std::chrono::milliseconds(180));
        auto m = c.CreateVector3KeyFrameAnimation();
        m.InsertKeyFrame(0, { 0, 32, 0 });
        m.InsertKeyFrame(1, { 0, 0, 0 }, c.CreateCubicBezierEasingFunction({ 0.1f, 0.9f }, { 0.2f, 1 }));
        m.Duration(std::chrono::milliseconds(300));
        v.StartAnimation(L"Opacity", o);
        v.StartAnimation(L"Translation", m);
    }

    // layout is already final here, this only plays the way to it
    void StartMenu::AnimateWidth(double from, double left)
    {
        double to = MenuRoot().Width(), shift = left - MenuRoot().Margin().Left;
        if (from == to || !st::g_options.visible) return;
        // the window is cut to the new size, needs more room till its done
        if (resizeStarted) resizeStarted();
        widthAnimation = Media::Animation::Storyboard();
        auto add = [&](DependencyObject const& what, const wchar_t* property, double a, double b)
        {
            Media::Animation::DoubleAnimation d;
            d.From(a);
            d.To(b);
            d.EnableDependentAnimation(true);
            d.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(250)));
            Media::Animation::CubicEase ease;
            ease.EasingMode(Media::Animation::EasingMode::EaseOut);
            d.EasingFunction(ease);
            Media::Animation::Storyboard::SetTarget(d, what);
            Media::Animation::Storyboard::SetTargetProperty(d, property);
            widthAnimation.Children().Append(d);
        };
        add(MenuRoot(), L"Width", from, to);
        add(MenuMove(), L"X", shift, 0);
        widthAnimation.Completed([this](auto&&, auto&&)
        {
            widthAnimation.Stop();
            if (resizeFinished && st::g_options.visible) resizeFinished();
        });
        widthAnimation.Begin();
    }

    void StartMenu::LoadUser()
    {
        wchar_t name[256]{};
        ULONG n = 256;
        if (!GetUserNameExW(NameDisplay, name, &n) || !*name)
        {
            DWORD m = 256;
            GetUserNameW(name, &m);
        }
        UserNameText().Text(name);
        UserPicture().DisplayName(name);
        Controls::ToolTipService::SetToolTip(UserButton(), box_value(hstring(name)));

        HANDLE token;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return;
        BYTE buf[256];
        DWORD size = sizeof(buf);
        PWSTR sid = nullptr;
        if (GetTokenInformation(token, TokenUser, buf, size, &size)) ConvertSidToStringSidW(((TOKEN_USER*)buf)->User.Sid, &sid);
        CloseHandle(token);
        if (!sid) return;
        std::wstring key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\") + sid;
        LocalFree(sid);
        for (auto value : { L"Image96", L"Image64", L"Image48", L"Image192" })
        {
            wchar_t path[MAX_PATH]{};
            DWORD bytes = sizeof(path);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), value, RRF_RT_REG_SZ, nullptr, path, &bytes) != ERROR_SUCCESS || !PathFileExistsW(path)) continue;
            UserPicture().ProfilePicture(Media::Imaging::BitmapImage(wf::Uri(path)));
            return;
        }
    }

    // ---- size

    bool StartMenu::TilesVisible() const { return showTiles && (!store.Empty() || draggingApp || !showList); }

    double StartMenu::WidthWith(int cols) const
    {
        // the app view is always this wide in w10
        double w = views ? appsView ? Bar() + 332 : Bar() + 18 + st::GroupsPanel::WidthFor(cols) + st::g_skin.right
            : TilesVisible() ? TilesLeft() + st::GroupsPanel::WidthFor(cols) + st::g_skin.right : Bar() + 276;
        // all the buttons and the picture have to fit
        return bottomBar ? std::max(w, 60 + BarStep * barButtons) : w;
    }

    StartMenu::Area StartMenu::Layout(double w, double h)
    {
        hostW = w;
        hostH = h;
        double gap = docked ? 0 : 10;
        while (columns > 1 && WidthWith(columns) > w - 2 * gap) columns--;
        double mw = WidthWith(columns), mh = std::clamp(height, 400.0, std::max(400.0, h - 2 * gap));
        double x = gap, y = gap;
        if (edge == st::Edge::Right) x = std::max(0.0, w - mw - gap);
        else if (edge != st::Edge::Left && look.centered) x = std::max(0.0, std::floor((w - mw) / 2));
        if (edge == st::Edge::Bottom) y = h - mh - gap;
        else if (Sideways() && look.centered) y = std::max(0.0, std::floor((h - mh) / 2));

        MenuRoot().VerticalAlignment(edge == st::Edge::Bottom ? VerticalAlignment::Bottom : VerticalAlignment::Top);
        MenuRoot().Margin(edge == st::Edge::Bottom ? Thickness{ x, 0, 0, gap } : Thickness{ x, y, 0, 0 });
        PlaceGrips();
        MenuRoot().Width(mw);
        MenuRoot().Height(mh);
        double r = docked || !st::g_options.round ? 0 : 10;
        // setting these again makes new clips, dont do that on every frame
        if (Body().CornerRadius().TopLeft != r)
        {
            Acrylic().CornerRadius({ r, r, r, r });
            Solid().CornerRadius({ r, r, r, r });
            Body().CornerRadius({ r, r, r, r });
            Frame().CornerRadius({ r, r, r, r });
        }
        // no line where it touches the taskbar or the edge of the screen
        Thickness line{ x < 1 ? 0.0 : 1.0, y < 1 ? 0.0 : 1.0, x + mw > w - 1 ? 0.0 : 1.0, y + mh > h - 1 ? 0.0 : 1.0 };
        if (Frame().BorderThickness() != line) Frame().BorderThickness(line);
        mux::CornerRadius rail = bottomBar ? mux::CornerRadius{ 0, 0, r, r } : mux::CornerRadius{ r, 0, 0, r };
        if (Rail().CornerRadius() != rail) Rail().CornerRadius(rail);

        TilesArea().Visibility(TilesVisible() ? Visibility::Visible : Visibility::Collapsed);
        double top = bottomBar && views ? 48 : 0, bottom = bottomBar ? BarHeight : 0, listLeft = Bar() + st::g_skin.listLeft + (views ? 3 : 0);
        TilesArea().Margin({ TilesLeft() - 8, top, 0, bottom });
        ListArea().Width(TilesVisible() ? st::g_skin.listWidth : mw - listLeft - (views ? 1 : 3));
        ListArea().Margin({ listLeft, 7 + top, 0, bottom });
        if (bottomBar)
        {
            double room = mw - 60 - BarStep * barButtons - 14;
            UserNameText().Visibility(room < 40 ? Visibility::Collapsed : Visibility::Visible);
            UserNameText().MaxWidth(std::max(0.0, room));
        }
        SurfacePanel().Margin(TilesArea().Margin());
        RightGrip().Visibility(TilesVisible() ? Visibility::Visible : Visibility::Collapsed);
        if (board->columns != columns)
        {
            board->columns = columns;
            board->InvalidateMeasure();
        }
        Overlay().Visibility(st::g_skin.overlay ? Visibility::Visible : Visibility::Collapsed);
        // tight, theres nothing to see around it and clicks should go through
        return { x, y, x + mw, y + mh };
    }

    void StartMenu::HookGrip(Controls::Border const& grip, bool gx, bool gy)
    {
        using Microsoft::UI::Input::InputSystemCursor;
        using Microsoft::UI::Input::InputSystemCursorShape;
        // the corner gets its own in PlaceGrips
        if (gx != gy) grip.as<IUIElementProtected>().ProtectedCursor(InputSystemCursor::Create(gx ? InputSystemCursorShape::SizeWestEast : InputSystemCursorShape::SizeNorthSouth));

        struct Drag { wf::Point start; double w, h; };
        auto d = std::make_shared<Drag>();
        grip.PointerPressed([this, d](Object const& s, Input::PointerRoutedEventArgs const& e)
        {
            if (!s.as<UIElement>().CapturePointer(e.Pointer())) return;
            *d = { e.GetCurrentPoint(Desk()).Position(), MenuRoot().Width(), MenuRoot().Height() };
            resizing = true;
            resizeDirty = false;
            surface->Stop();
            e.Handled(true);
            if (resizeStarted) resizeStarted();
            // once per frame is enough, a fast mouse sends way more than that
            resizeFrame = Media::CompositionTarget::Rendering([this](auto&&, auto&&)
            {
                if (!resizeDirty) return;
                resizeDirty = false;
                Layout(hostW, hostH);
            });
        });
        grip.PointerMoved([this, d, gx, gy](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (!resizing) return;
            auto p = e.GetCurrentPoint(Desk()).Position();
            double oldHeight = height;
            int oldColumns = columns;
            // whole pixels, halves make the edge shimmer
            double down = p.Y - d->start.Y, right = p.X - d->start.X;
            if (edge == st::Edge::Bottom) down = -down;
            if (edge == st::Edge::Right) right = -right;
            if (Sideways() && look.centered) down *= 2;
            if (gy) height = std::clamp(std::round(d->h + down), 400.0, std::max(400.0, hostH - 20));
            if (gx && TilesVisible())
            {
                // centered menu grows both ways, so the edge has to stay under the mouse
                double want = d->w + right * (look.centered && !Sideways() ? 2 : 1);
                double step = WidthWith(2) - WidthWith(1);
                // has to go a bit past the middle, otherwise it flips back and forth there
                double at = 1 + (want - WidthWith(1)) / step;
                if (std::abs(at - columns) > 0.6) columns = std::max(1, (int)std::lround(at));
                while (columns > 1 && WidthWith(columns) > hostW - (docked ? 0 : 20)) columns--;
            }
            if (height != oldHeight || columns != oldColumns) resizeDirty = true;
        });
        auto finish = [this](Object const& s, Input::PointerRoutedEventArgs const&)
        {
            if (!resizing) return;
            resizing = false;
            Media::CompositionTarget::Rendering(resizeFrame);
            s.as<UIElement>().ReleasePointerCaptures();
            st::Config::Get().Set({ { L"MenuColumns", std::to_wstring(columns) }, { L"MenuHeight", std::to_wstring((int)std::lround(height)) } });
            if (resizeFinished) resizeFinished();
        };
        grip.PointerReleased(finish);
        grip.PointerCaptureLost(finish);
    }

    // ---- open and close

    // whole menu slides out from behind the taskbar
    // always the edges far from the taskbar
    void StartMenu::PlaceGrips()
    {
        if (gripsFor == edge) return;
        gripsFor = edge;
        auto v = edge == st::Edge::Bottom ? VerticalAlignment::Top : VerticalAlignment::Bottom;
        auto h = edge == st::Edge::Right ? HorizontalAlignment::Left : HorizontalAlignment::Right;
        TopGrip().VerticalAlignment(v);
        RightGrip().HorizontalAlignment(h);
        CornerGrip().VerticalAlignment(v);
        CornerGrip().HorizontalAlignment(h);
        using Microsoft::UI::Input::InputSystemCursor;
        using Microsoft::UI::Input::InputSystemCursorShape;
        bool rising = (v == VerticalAlignment::Top) == (h == HorizontalAlignment::Right);
        CornerGrip().as<IUIElementProtected>().ProtectedCursor(InputSystemCursor::Create(rising ? InputSystemCursorShape::SizeNortheastSouthwest : InputSystemCursorShape::SizeNorthwestSoutheast));
    }

    // how far to move to get behind the taskbar
    double StartMenu::Away() const
    {
        auto root = const_cast<StartMenu*>(this)->MenuRoot();
        double d = (Sideways() ? root.Width() : root.Height()) + 12;
        return edge == st::Edge::Top || edge == st::Edge::Left ? -d : d;
    }

    void StartMenu::Slide(double from, double to, bool out, std::function<void()> done)
    {
        if (slide) slide.Stop();
        slide = nullptr;
        if (widthAnimation) widthAnimation.Stop();
        MenuMove().X(Sideways() ? to : 0);
        MenuMove().Y(Sideways() ? 0 : to);
        if (!st::g_options.animations) { if (done) done(); return; }
        // values from the windows 11 motion docs: direct entrance and gentle exit. w10 has its own pair
        bool w10 = st::g_options.Win10();
        Media::Animation::DoubleAnimationUsingKeyFrames a;
        Media::Animation::DiscreteDoubleKeyFrame first;
        first.KeyTime(Media::Animation::KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(0)));
        first.Value(from);
        Media::Animation::SplineDoubleKeyFrame second;
        second.KeyTime(Media::Animation::KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(out ? 167 : w10 ? 367 : 250)));
        second.Value(to);
        Media::Animation::KeySpline curve;
        curve.ControlPoint1(w10 ? out ? wf::Point{ 0.7f, 0 } : wf::Point{ 0.1f, 0.9f } : out ? wf::Point{ 1, 0 } : wf::Point{ 0, 0 });
        curve.ControlPoint2(w10 ? out ? wf::Point{ 1, 0.5f } : wf::Point{ 0.2f, 1 } : out ? wf::Point{ 1, 1 } : wf::Point{ 0, 1 });
        second.KeySpline(curve);
        a.KeyFrames().Append(first);
        a.KeyFrames().Append(second);
        Media::Animation::Storyboard::SetTarget(a, MenuMove());
        Media::Animation::Storyboard::SetTargetProperty(a, Sideways() ? L"X" : L"Y");
        slide = Media::Animation::Storyboard();
        slide.Children().Append(a);
        slide.Completed([done](auto&&, auto&&) { if (done) done(); });
        slide.Begin();
    }

    void StartMenu::AnimateOpen(std::function<void()> done)
    {
        Slide(Away(), 0, false, done);
        if (!st::g_options.Win10() || !st::g_options.animations) return;
        // tiles and the list come a bit behind the background
        auto late = [](UIElement const& what, float way, int ms)
        {
            auto v = Hosting::ElementCompositionPreview::GetElementVisual(what);
            Hosting::ElementCompositionPreview::SetIsTranslationEnabled(what, true);
            auto m = v.Compositor().CreateVector3KeyFrameAnimation();
            m.InsertKeyFrame(0, { 0, way, 0 });
            m.InsertKeyFrame(1, { 0, 0, 0 }, v.Compositor().CreateCubicBezierEasingFunction({ 0.1f, 0.9f }, { 0.2f, 1 }));
            m.Duration(std::chrono::milliseconds(ms));
            v.StartAnimation(L"Translation", m);
        };
        float way = edge == st::Edge::Top ? -1.0f : 1.0f;
        late(AppList(), 40 * way, 500);
        late(BoardFade(), 80 * way, 600);
    }
    void StartMenu::AnimateClose(std::function<void()> done) { Slide(Sideways() ? MenuMove().X() : MenuMove().Y(), Away(), true, done); }

    void StartMenu::Opened()
    {
        st::g_options.visible = true;
        Focus(FocusState::Programmatic);
        for (auto& [k, t] : tiles) t->PlayLive(st::g_options.live);
        RefreshLive();
        liveTimer.Start();
    }

    // back to how it should look next time, nobody sees it now
    void StartMenu::Closed()
    {
        st::g_options.visible = false;
        liveTimer.Stop();
        CancelDrag();
        surface->Stop();
        for (auto& [k, t] : tiles)
        {
            t->PlayLive(false);
            st::hover::Reset(*t);
        }
        // parked below, so the next open doesnt flash it in place first
        if (slide) slide.Stop();
        if (widthAnimation) widthAnimation.Stop();
        double parked = st::g_options.animations ? Away() : 0;
        MenuMove().X(Sideways() ? parked : 0);
        MenuMove().Y(Sideways() ? 0 : parked);
        FoldRail();
        ShowLetters(false);
        if (appsView)
        {
            appsView = false;
            PickView();
        }
        BuildRows();
        if (rows.Size()) AppList().ScrollIntoView(rows.GetAt(0));
        TilesArea().ChangeView(nullptr, 0.0, nullptr, true);
    }

    // ---- left bar

    void StartMenu::FoldRail()
    {
        if (bottomBar) return;
        railOpen = false;
        Views().IsPaneOpen(false);
        if (railAnimation) railAnimation.Stop();
        Rail().Width(48);
        Rail().Background(nullptr);
        RailLine().Visibility(Visibility::Collapsed);
    }

    void StartMenu::OpenRail(bool on)
    {
        if (bottomBar || (!on && !railOpen)) return;
        railOpen = on;
        Views().IsPaneOpen(on);
        if (on)
        {
            Media::AcrylicBrush b;
            Windows::UI::Color t = look.accent ? look.accentDark : look.light ? Windows::UI::Color{ 255, 0xF3, 0xF3, 0xF3 } : st::g_options.Win10() ? Windows::UI::Color{ 255, 0x1F, 0x1F, 0x1F } : Windows::UI::Color{ 255, 0x20, 0x20, 0x20 };
            b.TintColor(t);
            b.FallbackColor(t);
            b.TintOpacity(look.accent ? 0.8 : look.light ? 0 : 0.5);
            b.TintLuminosityOpacity(look.accent ? 0.8 : look.light ? 0.9 : 0.96);
            b.AlwaysUseFallback(!look.transparency);
            Rail().Background(b);
            RailLine().Visibility(Visibility::Visible);
        }
        double from = Rail().ActualWidth(), to = on ? 240 : 48;
        if (railAnimation) railAnimation.Stop();
        Rail().Width(to);
        if (!st::g_options.animations) { if (!on) FoldRail(); return; }
        Media::Animation::DoubleAnimation a;
        a.From(from);
        a.To(to);
        a.EnableDependentAnimation(true);
        a.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(160)));
        Media::Animation::CubicEase ease;
        ease.EasingMode(Media::Animation::EasingMode::EaseOut);
        a.EasingFunction(ease);
        Media::Animation::Storyboard::SetTarget(a, Rail());
        Media::Animation::Storyboard::SetTargetProperty(a, L"Width");
        railAnimation = Media::Animation::Storyboard();
        railAnimation.Children().Append(a);
        railAnimation.Completed([this](auto&&, auto&&) { if (!railOpen) { Rail().Background(nullptr); RailLine().Visibility(Visibility::Collapsed); } });
        railAnimation.Begin();
    }

    void StartMenu::Hamburger_Click(Object const&, RoutedEventArgs const&) { OpenRail(!railOpen); }
    void StartMenu::Place_Click(Object const& s, RoutedEventArgs const&) { OpenPlace(std::wstring(unbox_value<hstring>(s.as<FrameworkElement>().Tag()))); }

    void StartMenu::OpenPlace(std::wstring const& target)
    {
        Host::Get().Close(false);
        st::Run(target);
    }

    static void Hidden(std::wstring cmd)
    {
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return;
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }

    void StartMenu::Account_Click(Object const&, RoutedEventArgs const&) { OpenPlace(L"ms-settings:yourinfo"); }
    void StartMenu::Lock_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); LockWorkStation(); }
    void StartMenu::SignOut_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); Hidden(L"shutdown.exe /l"); }
    void StartMenu::Sleep_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); std::thread([] { SetSuspendState(FALSE, FALSE, FALSE); }).detach(); }
    void StartMenu::Hibernate_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); std::thread([] { SetSuspendState(TRUE, FALSE, FALSE); }).detach(); }
    void StartMenu::Shutdown_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); Hidden(L"shutdown.exe /s /hybrid /t 0"); }
    void StartMenu::Restart_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(true); Hidden(L"shutdown.exe /r /t 0"); }
    void StartMenu::OpenSettings_Click(Object const&, RoutedEventArgs const&) { Host::Get().Close(false); Host::Get().OpenSettings(); }
    void StartMenu::Exit_Click(Object const&, RoutedEventArgs const&) { Host::Get().Exit(); }

    // ---- app list

    void StartMenu::ReloadApps()
    {
        if (loading) { reloadAgain = true; return; }
        loading = true;
        std::thread([ui = DispatcherQueue(), weak = get_weak()]
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            std::vector<st::AppPtr> found;
            try
            {
                found = st::TakeEarly();
                if (found.empty()) found = st::FindApps();
            }
            catch (...) { st::LogError(L"app list"); }
            CoUninitialize();
            ui.TryEnqueue([weak, found]
            {
                auto me = weak.get();
                if (!me) return;
                me->loading = false;
                if (!found.empty()) me->apps = found;
                me->BuildRows();
                me->WaitForIcons();
                if (std::exchange(me->reloadAgain, false)) me->ReloadApps();
            });
        }).detach();
    }

    // first time only: the menu stays hidden until the visible part of the list has its icons, but not forever
    void StartMenu::WaitForIcons()
    {
        if (listReady || iconTimer) return;
        iconTimer = DispatcherTimer();
        iconTimer.Interval(std::chrono::milliseconds(20));
        iconTimer.Tick([this, end = GetTickCount64() + 1000](auto&&, auto&&)
        {
            bool all = true;
            for (uint32_t i = 0; i < rows.Size() && i < 22 && all; i++)
            {
                auto r = get_self<AppItem>(rows.GetAt(i).as<Startify::AppItem>());
                all = !r->app || r->app->icon;
            }
            if (!all && GetTickCount64() < end) return;
            iconTimer.Stop();
            listReady = true;
            if (listShown) listShown();
        });
        iconTimer.Start();
    }

    Startify::AppItem StartMenu::Row(int kind, st::AppPtr const& app, std::wstring const& title)
    {
        auto i = make_self<AppItem>();
        i->kind = kind;
        i->app = app;
        i->title = title;
        if (app && !app->icon)
            st::WantIcon(app->IconName(), 24, [app, weak = i->get_weak()](Media::ImageSource const& icon)
            {
                app->icon = icon;
                if (auto me = weak.get()) me->Raise(L"Icon");
            });
        return i.as<Startify::AppItem>();
    }

    void StartMenu::BuildRows()
    {
        if (apps.empty()) return;
        auto& c = st::Config::Get();
        std::vector<Object> list;
        std::vector<st::AppPtr> flat, apps = this->apps;
        if (auto hidden = c.Hidden(); !hidden.empty())
        {
            auto gone = [&](st::AppPtr const& a) { return hidden.contains(st::Lower(a->Id())); };
            std::erase_if(apps, gone);
            for (auto& a : apps)
            {
                if (!a->folder || std::none_of(a->children.begin(), a->children.end(), gone)) continue;
                // the settings still need the full one
                a = std::make_shared<st::App>(*a);
                std::erase_if(a->children, gone);
            }
            std::erase_if(apps, [](st::AppPtr const& a) { return a->folder && a->children.empty(); });
        }
        for (auto& a : apps)
        {
            if (!a->folder) flat.push_back(a);
            for (auto& f : a->children) flat.push_back(f);
        }

        recentHeader = nullptr;
        if (c.Flag(L"ShowRecentlyAdded"))
        {
            auto recent = flat;
            time_t week = time(nullptr) - 7 * 24 * 3600;
            std::erase_if(recent, [&](auto& a) { return a->added < week; });
            std::sort(recent.begin(), recent.end(), [](auto& a, auto& b) { return a->added > b->added; });
            if (recent.size() > 3) recent.resize(3);
            if (!recent.empty()) list.push_back(recentHeader = Row(AppItem::HeaderKind, nullptr, std::wstring(st::Tr(L"Recently added"))));
            for (auto& a : recent) list.push_back(Row(AppItem::AppKind, a, a->title));
        }
        if (c.Flag(L"ShowMostUsed") && look.trackApps)
        {
            auto counts = usage.Counts();
            std::vector<std::pair<int, st::AppPtr>> most;
            for (auto& a : flat)
            {
                auto it = counts.find(st::Lower(a->Id()));
                if (it != counts.end() && it->second > 1) most.emplace_back(it->second, a);
            }
            std::stable_sort(most.begin(), most.end(), [](auto& a, auto& b) { return a.first > b.first; });
            if (most.size() > 6) most.resize(6);
            if (!most.empty()) list.push_back(Row(AppItem::HeaderKind, nullptr, std::wstring(st::Tr(L"Most used"))));
            for (auto& m : most) list.push_back(Row(AppItem::AppKind, m.second, m.second->title));
        }

        headers.clear();
        // & first, then #, then letters in whatever order the names came
        auto rank = [](std::wstring const& l) { return l == L"&" ? 0 : l == L"#" ? 1 : 2; };
        auto sorted = apps;
        std::stable_sort(sorted.begin(), sorted.end(), [&](auto& a, auto& b) { return rank(st::Letter(a->title)) < rank(st::Letter(b->title)); });
        std::wstring last;
        for (auto& a : sorted)
        {
            std::wstring l = st::Letter(a->title);
            if (l != last && !headers.count(l))
            {
                auto h = Row(AppItem::HeaderKind, nullptr, l);
                headers.insert_or_assign(l, h);
                list.push_back(h);
            }
            last = l;
            list.push_back(Row(a->folder ? AppItem::FolderKind : AppItem::AppKind, a, a->title));
        }
        rows.ReplaceAll(list);
    }

    void StartMenu::ToggleFolder(com_ptr<AppItem> const& item)
    {
        uint32_t at;
        if (!rows.IndexOf(item.as<Object>(), at)) return;
        item->open = !item->open;
        item->Raise(L"Chevron");
        for (size_t i = 0; i < item->app->children.size(); i++)
        {
            auto& a = item->app->children[i];
            if (item->open) rows.InsertAt(at + 1 + (uint32_t)i, Row(AppItem::ChildKind, a, a->title));
            else rows.RemoveAt(at + 1);
        }
    }

    static com_ptr<AppItem> Impl(Object const& o)
    {
        auto i = o.try_as<Startify::AppItem>();
        return i ? get_self<AppItem>(i)->get_strong() : nullptr;
    }

    void StartMenu::AppList_ItemClick(Object const&, Controls::ItemClickEventArgs const& e)
    {
        auto i = Impl(e.ClickedItem());
        if (!i) return;
        if (i->kind == AppItem::HeaderKind) ShowLetters(true);
        else if (i->kind == AppItem::FolderKind) ToggleFolder(i);
        else Launch(i->app->path, i->app->aumid, false);
    }

    // semantic zoom from w10: the list goes away from you, the letters come down on it. and back
    void StartMenu::Zoom(bool letters)
    {
        using namespace Microsoft::UI::Composition;
        int mine = ++zoomRun;
        auto done = [this, letters]
        {
            LetterArea().Visibility(letters ? Visibility::Visible : Visibility::Collapsed);
            AppList().Visibility(letters ? Visibility::Collapsed : Visibility::Visible);
        };
        auto list = Hosting::ElementCompositionPreview::GetElementVisual(AppList()), over = Hosting::ElementCompositionPreview::GetElementVisual(LetterArea());
        auto c = list.Compositor();
        if (!st::g_options.animations || !st::g_options.visible)
        {
            for (auto const& v : { list, over })
            {
                v.StopAnimation(L"Scale");
                v.StopAnimation(L"Opacity");
                v.Scale({ 1, 1, 1 });
                v.Opacity(1);
            }
            done();
            return;
        }
        LetterArea().Visibility(Visibility::Visible);
        AppList().Visibility(Visibility::Visible);
        auto area = Hosting::ElementCompositionPreview::GetElementVisual(ListArea());
        if (!area.Clip()) area.Clip(c.CreateInsetClip());
        wf::Numerics::float3 middle{ (float)ListArea().ActualWidth() / 2, (float)ListArea().ActualHeight() / 2, 0 };
        auto curve = c.CreateCubicBezierEasingFunction({ 0.25f, 0.25f }, { 0.15f, 1 });
        auto batch = c.CreateScopedBatch(CompositionBatchTypes::Animation);
        auto go = [&](Visual const& v, bool in, float away)
        {
            v.CenterPoint(middle);
            auto s = c.CreateVector3KeyFrameAnimation();
            if (in) s.InsertKeyFrame(0, { away, away, 1 });
            s.InsertKeyFrame(1, in ? wf::Numerics::float3{ 1, 1, 1 } : wf::Numerics::float3{ away, away, 1 }, curve);
            s.Duration(std::chrono::milliseconds(600));
            auto o = c.CreateScalarKeyFrameAnimation();
            if (in) o.InsertKeyFrame(0, 0);
            o.InsertKeyFrame(1, in ? 1.0f : 0.0f, c.CreateLinearEasingFunction());
            o.Duration(std::chrono::milliseconds(in ? 380 : 260));
            v.StartAnimation(L"Scale", s);
            v.StartAnimation(L"Opacity", o);
        };
        go(list, !letters, 0.5f);
        go(over, letters, 2);
        batch.End();
        batch.Completed([this, mine, done](auto&&, auto&&) { if (mine == zoomRun) done(); });
    }

    void StartMenu::ShowLetters(bool on)
    {
        bool was = LetterArea().Visibility() == Visibility::Visible && LetterArea().IsHitTestVisible();
        LetterArea().IsHitTestVisible(on);
        AppList().IsHitTestVisible(!on);
        if (was != on || !st::g_options.visible) Zoom(on);
        if (!on) return;
        Letters().Children().Clear();
        // whole alphabet of the system language, w10 took it from the same place
        std::vector<std::wstring> all;
        try
        {
            for (auto const& g : Windows::Globalization::Collation::CharacterGroupings())
            {
                std::wstring l(g.Label());
                if (l.size() == 1 && std::find(all.begin(), all.end(), l) == all.end()) all.push_back(l);
            }
        }
        catch (...) { st::LogError(L"alphabet"); }
        if (all.size() < 10)
        {
            all = { L"&", L"#" };
            for (wchar_t c = L'A'; c <= L'Z'; c++) all.push_back(std::wstring(1, c));
        }
        auto style = st::ThemeStyle(L"RailButton");
        auto add = [&](Object const& what, Startify::AppItem const& to)
        {
            Controls::Button b;
            b.Style(style);
            b.Width(52);
            b.Height(54);
            b.FontSize(20);
            b.FontFamily(Media::FontFamily(st::g_skin.bigFont));
            if (!st::g_options.round) b.CornerRadius(mux::CornerRadius{});
            b.HorizontalContentAlignment(HorizontalAlignment::Center);
            b.Content(what);
            b.IsEnabled(to != nullptr);
            b.Click([this, to](auto&&, auto&&)
            {
                ShowLetters(false);
                AppList().ScrollIntoView(to, Controls::ScrollIntoViewAlignment::Leading);
            });
            Letters().Children().Append(b);
        };
        auto icon = [](const wchar_t* glyph)
        {
            Controls::FontIcon i;
            i.Glyph(glyph);
            i.FontSize(20);
            return i;
        };
        add(icon(L"\uE823"), recentHeader);
        for (auto& l : all)
        {
            auto it = headers.find(l);
            add(box_value(hstring(l)), it == headers.end() ? nullptr : it->second);
        }
        // other alphabets sit under the globe
        Startify::AppItem other{ nullptr };
        for (auto& [l, h] : headers) if (!other && std::find(all.begin(), all.end(), l) == all.end()) other = h;
        add(icon(L"\uE774"), other);
    }

    void StartMenu::LetterArea_Tapped(Object const&, Input::TappedRoutedEventArgs const&) { ShowLetters(false); }

    void StartMenu::AppList_ContextRequested(UIElement const&, Input::ContextRequestedEventArgs const& e)
    {
        auto o = e.OriginalSource().try_as<DependencyObject>();
        while (o && !o.try_as<Controls::ListViewItem>()) o = Media::VisualTreeHelper::GetParent(o);
        auto i = o ? Impl(o.as<Controls::ListViewItem>().Content()) : nullptr;
        if (!i || !i->app || i->kind == AppItem::FolderKind) return;
        e.Handled(true);
        picked = i->app;
        pickedRow = o.as<FrameworkElement>();
        FillMore(picked->path, picked->family, picked->aumid, TaskbarItem(), TaskbarIcon(), AdminItem(), LocationItem(), AppSettingsItem(), ReviewItem());
        bool pinned = store.Find(*picked) != nullptr;
        PinItem().Text(st::Tr(pinned ? L"Unpin from Start" : L"Pin to Start"));
        PinIcon().Glyph(pinned ? L"\uE77A" : L"\uE718");
        PinItem().Visibility(showTiles || views ? Visibility::Visible : Visibility::Collapsed);
        Controls::Primitives::FlyoutShowOptions opt;
        wf::Point p;
        if (e.TryGetPosition(AppList(), p)) opt.Position(wf::IReference<wf::Point>(p));
        AppMenu().ShowAt(AppList(), opt);
    }

    void StartMenu::Pin_Click(Object const&, RoutedEventArgs const&)
    {
        if (!picked) return;
        if (auto t = store.Find(*picked)) Unpin(t);
        else PinLast(*picked);
    }

    void StartMenu::PinLast(st::App const& app)
    {
        auto last = store.groups.empty() ? nullptr : store.groups.back();
        if (!store.Pin(app, last, last ? (int)last->tiles.size() : 0)) return;
        RebuildTiles();
        Host::Get().Place();
    }

    // "pin to start" in explorer and everywhere else in windows
    void StartMenu::SystemPins(std::vector<std::wstring> const& added, std::vector<std::wstring> const& removed)
    {
        auto find = [&](std::wstring const& id) -> st::AppPtr
        {
            for (auto& a : apps)
            {
                if (!a->folder && st::Same(a->Id(), id)) return a;
                for (auto& c : a->children) if (st::Same(c->Id(), id)) return c;
            }
            // pinning an exe makes a shortcut a moment before, the list may not have it yet
            return st::AppFromFile(id);
        };
        for (auto& id : added)
        {
            auto a = find(id);
            st::Log(L"windows pinned " + id + (a ? L"" : L", no idea what it is"));
            if (a) PinLast(*a);
        }
        for (auto& id : removed)
        {
            st::App a;
            (id.find(L'!') != std::wstring::npos && id.find(L'\\') == std::wstring::npos ? a.aumid : a.path) = id;
            st::Log(L"windows unpinned " + id);
            if (auto t = store.Find(a)) Unpin(t);
        }
    }

    void StartMenu::Admin_Click(Object const&, RoutedEventArgs const&) { if (picked) Launch(picked->path, picked->aumid, true); }
    void StartMenu::Taskbar_Click(Object const&, RoutedEventArgs const&) { if (picked) st::ToggleTaskbar(picked->path, picked->aumid); }
    void StartMenu::Review_Click(Object const&, RoutedEventArgs const&) { if (picked) OpenPlace(L"ms-windows-store://review/?PFN=" + picked->family); }
    void StartMenu::AppSettings_Click(Object const&, RoutedEventArgs const&) { OpenPlace(L"ms-settings:appsfeatures"); }

    // tiles and the list have the same "more"
    void StartMenu::FillMore(std::wstring const& path, std::wstring const& family, std::wstring const& aumid, Controls::MenuFlyoutItem const& taskbar, Controls::FontIcon const& icon,
        UIElement const& admin, UIElement const& location, UIElement const& settings, UIElement const& review)
    {
        auto show = [](UIElement const& e, bool on) { e.Visibility(on ? Visibility::Visible : Visibility::Collapsed); };
        bool packaged = !aumid.empty() || !family.empty();
        bool pinned = st::OnTaskbar(path, aumid);
        taskbar.Text(st::Tr(pinned ? L"Unpin from taskbar" : L"Pin to taskbar"));
        icon.Glyph(pinned ? L"\uE77A" : L"\uE718");
        show(admin, !packaged);
        show(location, !packaged);
        show(settings, packaged);
        show(review, st::FromStore(family));
    }

    // same switches as the real one, hibernate is off there until someone turns it on in power options
    void StartMenu::PowerMenu_Opening(Object const&, Object const&)
    {
        SYSTEM_POWER_CAPABILITIES c{};
        GetPwrCapabilities(&c);
        auto on = [](const wchar_t* name, DWORD v)
        {
            for (auto key : { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FlyoutMenuSettings", L"SOFTWARE\\Policies\\Microsoft\\Windows\\Explorer" })
            {
                DWORD size = sizeof(v);
                RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, nullptr, &v, &size);
            }
            return v != 0;
        };
        bool sleep = (c.SystemS1 || c.SystemS2 || c.SystemS3 || c.AoAc) && on(L"ShowSleepOption", 1);
        bool hibernate = c.SystemS4 && c.HiberFilePresent && on(L"ShowHibernateOption", 0);
        SleepItem().Visibility(sleep ? Visibility::Visible : Visibility::Collapsed);
        HibernateItem().Visibility(hibernate ? Visibility::Visible : Visibility::Collapsed);
    }

    void StartMenu::Location_Click(Object const&, RoutedEventArgs const&) { if (picked) ShowLocation(picked->path); }
    void StartMenu::Uninstall_Click(Object const&, RoutedEventArgs const&) { if (picked) Uninstall(picked->title, picked->family, pickedRow ? pickedRow : AppList().as<FrameworkElement>()); }

    void StartMenu::Launch(std::wstring const& path, std::wstring const& aumid, bool admin)
    {
        usage.Launched(aumid.empty() ? path : aumid);
        Host::Get().Close(false);
        st::Launch(path, aumid, admin);
    }

    void StartMenu::ShowLocation(std::wstring const& path)
    {
        Host::Get().Close(false);
        st::ShowInExplorer(path);
    }

    void StartMenu::Uninstall(std::wstring const& name, std::wstring const& family, FrameworkElement const& at)
    {
        // win32 has its own uninstallers, windows knows them better
        if (family.empty()) { OpenPlace(L"ms-settings:appsfeatures"); return; }

        // same little flyout as the real menu
        Controls::TextBlock title, text;
        title.Text(name);
        title.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
        text.Text(st::Tr(L"This app and its related info will be uninstalled."));
        text.TextWrapping(TextWrapping::Wrap);
        Controls::Button go;
        go.Content(box_value(st::Tr(L"Uninstall")));
        go.HorizontalAlignment(HorizontalAlignment::Right);
        go.MinWidth(120);
        go.Margin({ 0, 8, 0, 0 });
        go.Style(Application::Current().Resources().Lookup(box_value(L"AccentButtonStyle")).as<mux::Style>());
        Controls::StackPanel box;
        box.Spacing(4);
        box.Width(260);
        box.RequestedTheme(ActualTheme());
        for (UIElement e : { title.as<UIElement>(), text.as<UIElement>(), go.as<UIElement>() }) box.Children().Append(e);
        Controls::Flyout f;
        f.SystemBackdrop(st::FlyoutBackdrop());
        f.Content(box);
        f.Placement(Controls::Primitives::FlyoutPlacementMode::Bottom);
        go.Click([f, family](auto&&, auto&&)
        {
            f.Hide();
            std::thread([family] { st::UninstallPackage(family); }).detach();
        });
        // the context menu has to be gone first, it would take this one with it
        DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [f, at] { if (at.IsLoaded()) f.ShowAt(at); });
    }

    // ---- tiles

    // touches only what changed, anything taken out and put back blinks
    static void Sync(Controls::UIElementCollection const& now, std::vector<UIElement> const& want)
    {
        for (uint32_t i = now.Size(); i-- > 0;)
            if (std::find(want.begin(), want.end(), now.GetAt(i)) == want.end()) now.RemoveAt(i);
        for (uint32_t i = 0; i < want.size(); i++)
        {
            if (i < now.Size() && now.GetAt(i) == want[i]) continue;
            // this one goes further down, its turn comes later
            if (i + 1 < now.Size() && now.GetAt(i + 1) == want[i]) { now.RemoveAt(i); continue; }
            uint32_t at;
            if (now.IndexOf(want[i], at)) now.RemoveAt(at);
            now.InsertAt(i, want[i]);
        }
    }

    void StartMenu::RebuildTiles()
    {
        store.DropEmpty();
        std::vector<com_ptr<TileGroupControl>> old = std::move(groups);
        std::map<st::Tile*, com_ptr<TileControl>> kept;
        std::vector<std::vector<UIElement>> want;
        std::vector<UIElement> boards;
        groups.clear();
        for (auto& g : store.groups)
        {
            com_ptr<TileGroupControl> gc;
            for (auto& o : old) if (o->group == g) gc = o;
            if (!gc)
            {
                gc = make_self<TileGroupControl>();
                gc->Attach(g);
            }
            auto& mine = want.emplace_back();
            for (auto& t : g->tiles)
            {
                auto it = tiles.find(t.get());
                com_ptr<TileControl> tc = it != tiles.end() ? it->second : nullptr;
                if (!tc)
                {
                    tc = make_self<TileControl>();
                    tc->Attach(t);
                    tc->PlayLive(st::g_options.visible && st::g_options.live);
                }
                kept[t.get()] = tc;
                mine.push_back(tc.as<UIElement>());
            }
            boards.push_back(gc.as<UIElement>());
            groups.push_back(gc);
        }
        // everyone lets go first, a tile cant have two parents when it moves to another group
        for (auto& o : old)
        {
            auto at = std::find(groups.begin(), groups.end(), o);
            auto c = o->panel->Children();
            if (at == groups.end()) { c.Clear(); continue; }
            auto& mine = want[at - groups.begin()];
            for (uint32_t i = c.Size(); i-- > 0;) if (std::find(mine.begin(), mine.end(), c.GetAt(i)) == mine.end()) c.RemoveAt(i);
        }
        for (size_t i = 0; i < groups.size(); i++)
        {
            Sync(groups[i]->panel->Children(), want[i]);
            groups[i]->panel->InvalidateMeasure();
        }
        Sync(board->Children(), boards);
        tiles = std::move(kept);
        board->InvalidateMeasure();
    }

    void StartMenu::TilesChanged()
    {
        store.Save();
        surface->Stop();
        // the panel doesnt notice a new tile size by itself
        for (auto& g : groups) g->panel->InvalidateMeasure();
        board->InvalidateMeasure();
    }

    bool StartMenu::AddGif(std::wstring const& file)
    {
        if (!store.AddGif(file)) return false;
        RebuildTiles();
        Host::Get().Place();
        return true;
    }

    void StartMenu::UnpinGroup(st::GroupPtr const& g)
    {
        // one by one so gifs clean up after themselves, the group goes away with the last one
        for (auto& t : std::vector<st::TilePtr>(g->tiles)) store.Unpin(t);
        RebuildTiles();
        Host::Get().Place();
    }

    void StartMenu::Unpin(st::TilePtr const& t)
    {
        store.Unpin(t);
        RebuildTiles();
        Host::Get().Place();
    }

    void StartMenu::RefreshLive()
    {
        if (liveBusy || !st::g_options.live) return;
        std::vector<std::wstring> ids;
        for (auto& [k, c] : tiles) if (c->tile->live && !c->tile->aumid.empty()) ids.push_back(c->tile->aumid);
        if (ids.empty()) return;
        liveBusy = true;
        std::thread([ui = DispatcherQueue(), weak = get_weak(), ids]
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            std::map<std::wstring, st::LiveData> data;
            try { data = st::ReadLiveTiles(ids); }
            catch (...) { st::LogError(L"live tiles"); }
            CoUninitialize();
            ui.TryEnqueue([weak, data]
            {
                auto me = weak.get();
                if (!me) return;
                me->liveBusy = false;
                for (auto& [k, c] : me->tiles)
                {
                    auto it = data.find(st::Lower(c->tile->aumid));
                    auto fresh = it == data.end() ? st::LiveData{} : it->second;
                    // same xml -> leave it, otherwise every refresh would restart the animation
                    bool same = std::equal(fresh.content.begin(), fresh.content.end(), c->tile->content.begin(), c->tile->content.end(), [](auto& a, auto& b) { return a.source == b.source; });
                    c->tile->badge = fresh.badge;
                    if (!same) c->tile->content = fresh.content;
                    same ? c->RefreshBadge() : c->RefreshLive();
                }
            });
        }).detach();
    }

    // ---- dragging tiles and groups

    TileGroupControl* StartMenu::ControlOf(st::GroupPtr const& g)
    {
        for (auto& c : groups) if (c->group == g) return c.get();
        return nullptr;
    }

    TileGroupControl* StartMenu::GroupAt(wf::Point p, TileGroupControl* skip)
    {
        for (auto& c : groups)
        {
            if (c.get() == skip) continue;
            auto r = c->TransformToVisual(GroupsHost()).TransformBounds({ 0, 0, (float)c->ActualWidth(), (float)c->ActualHeight() });
            // little slack at the bottom so dropping under the last row still counts
            if (p.X >= r.X && p.X < r.X + r.Width && p.Y >= r.Y && p.Y < r.Y + r.Height + 20) return c.get();
        }
        return nullptr;
    }

    int StartMenu::IndexIn(TileGroupControl* g, wf::Point p, int skip)
    {
        return g->panel->IndexAt(GroupsHost().TransformToVisual(g->panel.as<UIElement>()).TransformPoint(p), skip);
    }

    // panels dont clip but they do overlap
    void StartMenu::Raise(int z)
    {
        for (DependencyObject o = dragged; o && o != GroupsHost(); o = Media::VisualTreeHelper::GetParent(o))
            if (auto u = o.try_as<UIElement>()) Controls::Canvas::SetZIndex(u, z);
    }

    void StartMenu::DragPressed(FrameworkElement const& what, st::TilePtr const& t, st::GroupPtr const& g, Input::PointerRoutedEventArgs const& e)
    {
        // touch is for scrolling
        if (e.Pointer().PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Touch) return;
        CancelDrag();
        dragged = what;
        dragTile = t;
        dragGroup = g ? g : store.GroupOf(t);
        dragStart = e.GetCurrentPoint(GroupsHost()).Position();
    }

    static int Find(st::GroupPtr const& g, st::TilePtr const& t)
    {
        return (int)(std::find(g->tiles.begin(), g->tiles.end(), t) - g->tiles.begin());
    }

    void StartMenu::DragMoved(Input::PointerRoutedEventArgs const& e)
    {
        if (!dragged) return;
        auto p = e.GetCurrentPoint(GroupsHost()).Position();
        double dx = p.X - dragStart.X, dy = p.Y - dragStart.Y;
        if (!dragging)
        {
            if (std::abs(dx) < 8 && std::abs(dy) < 8) return;
            dragging = true;
            surface->Stop();
            dragged.Opacity(0.85);
            if (dragTile) tiles[dragTile.get()]->Swallow();
            else if (st::g_options.animations)
            {
                Media::Animation::TransitionCollection moves;
                moves.Append(Media::Animation::RepositionThemeTransition());
                board.as<Controls::Panel>().ChildrenTransitions(moves);
            }
            Raise(100);
            dragTimer.Start();
        }
        dragPointer = e.GetCurrentPoint(TilesArea()).Position();
        DragUpdate();
    }

    void StartMenu::DragUpdate()
    {
        auto p = TilesArea().TransformToVisual(GroupsHost()).TransformPoint(dragPointer);
        double dx = p.X - dragStart.X, dy = p.Y - dragStart.Y;
        Media::TranslateTransform move;
        move.X(dx);
        move.Y(dy);
        dragged.RenderTransform(move);
        if (!dragTile)
        {
            // the others make room right away, no need to hit anything with the mouse
            int from = (int)(std::find(store.groups.begin(), store.groups.end(), dragGroup) - store.groups.begin());
            dropAt = board->IndexFor(from, dx, dy);
            board->Preview(from, dropAt);
            return;
        }
        auto home = ControlOf(dragGroup);
        int from = Find(dragGroup, dragTile);
        // over another group there is nothing to shuffle in ours
        if (home) home->panel->Preview(from, GroupAt(p, nullptr) == home ? IndexIn(home, p, from) : (int)dragGroup->tiles.size());
    }

    // holding something near the top or bottom scrolls
    void StartMenu::DragScroll()
    {
        if (!dragging) { dragTimer.Stop(); return; }
        double h = TilesArea().ActualHeight(), y = dragPointer.Y, by = 0;
        if (y < 40) by = -std::min(14.0, (40 - y) / 3);
        else if (y > h - 40) by = std::min(14.0, (y - h + 40) / 3);
        double to = std::clamp(TilesArea().VerticalOffset() + by, 0.0, TilesArea().ScrollableHeight());
        if (to == TilesArea().VerticalOffset()) return;
        TilesArea().ChangeView(nullptr, to, nullptr, true);
        DragUpdate();
    }

    void StartMenu::DragReleased(Input::PointerRoutedEventArgs const& e)
    {
        if (!dragged) return;
        auto p = e.GetCurrentPoint(GroupsHost()).Position();
        bool was = dragging;
        auto t = dragTile;
        auto g = dragGroup;
        int to = dropAt;
        CancelDrag();
        if (!was || !g) return;

        auto home = ControlOf(g);
        if (!t)
        {
            auto a = std::find(store.groups.begin(), store.groups.end(), g);
            if (a == store.groups.end() || to < 0 || to == a - store.groups.begin()) return;
            store.groups.erase(a);
            store.groups.insert(store.groups.begin() + std::min(to, (int)store.groups.size()), g);
        }
        else
        {
            auto over = GroupAt(p, nullptr);
            int from = Find(g, t);
            if (from >= (int)g->tiles.size()) return;
            st::GroupPtr target = over ? over->group : nullptr;
            int to = over ? IndexIn(over, p, over == home ? from : -1) : 0;
            if (target == g && to == from) return;
            // only tile of a group dropped on nothing, would end up in the same place
            if (!target && g->tiles.size() == 1) return;
            g->tiles.erase(g->tiles.begin() + from);
            if (!target)
            {
                target = std::make_shared<st::TileGroup>();
                store.groups.push_back(target);
            }
            target->tiles.insert(target->tiles.begin() + std::clamp(to, 0, (int)target->tiles.size()), t);
        }
        RebuildTiles();
        store.Save();
    }

    // comes before or after released depending on who had the capture, so let released win
    void StartMenu::DragLost()
    {
        if (!dragged) return;
        DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [weak = get_weak(), was = dragged]
        {
            auto me = weak.get();
            if (me && me->dragged == was) me->CancelDrag();
        });
    }

    void StartMenu::CancelDrag()
    {
        if (dragged)
        {
            if (dragging)
            {
                Raise(0);
                dragged.Opacity(1);
                dragged.RenderTransform(nullptr);
            }
            if (auto home = ControlOf(dragGroup)) home->panel->Preview(-1, -1);
            board.as<Controls::Panel>().ChildrenTransitions(nullptr);
            board->Preview(-1, -1);
        }
        dragTimer.Stop();
        dropAt = -1;
        dragged = nullptr;
        dragTile = nullptr;
        dragGroup = nullptr;
        dragging = false;
    }

    // ---- dragging apps from the list

    void StartMenu::AppList_DragItemsStarting(Object const&, Controls::DragItemsStartingEventArgs const& e)
    {
        auto i = e.Items().Size() ? Impl(e.Items().GetAt(0)) : nullptr;
        if (!showTiles || !i || !i->app || i->app->folder) { e.Cancel(true); return; }
        picked = i->app;
        e.Data().SetText(i->title);
        e.Data().RequestedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
        draggingApp = true;
        Host::Get().keepOpen = true;
        Host::Get().Place();
    }

    void StartMenu::AppList_DragItemsCompleted(Controls::ListViewBase const&, Controls::DragItemsCompletedEventArgs const&)
    {
        draggingApp = false;
        Host::Get().keepOpen = false;
        Host::Get().Place();
    }

    void StartMenu::TilesArea_DragOver(Object const&, DragEventArgs const& e)
    {
        if (!draggingApp) return;
        e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
        e.DragUIOverride().Caption(st::Tr(L"Pin to Start"));
        e.Handled(true);
    }

    void StartMenu::TilesArea_Drop(Object const&, DragEventArgs const& e)
    {
        if (!draggingApp || !picked) return;
        auto p = e.GetPosition(GroupsHost());
        auto over = GroupAt(p, nullptr);
        if (store.Pin(*picked, over ? over->group : nullptr, over ? IndexIn(over, p, -1) : 0)) RebuildTiles();
        e.Handled(true);
    }
}
