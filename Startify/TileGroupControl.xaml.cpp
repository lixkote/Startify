#include "pch.h"
#include "Core.h"
#include "TileGroupControl.xaml.h"
#include "StartMenu.xaml.h"
#if __has_include("TileGroupControl.g.cpp")
#include "TileGroupControl.g.cpp"
#endif

using namespace mux;

namespace winrt::Startify::implementation
{
    void TileGroupControl::InitializeComponent()
    {
        TileGroupControlT::InitializeComponent();
        st::TranslateMenu(GroupMenu().Items());
        GroupMenu().SystemBackdrop(st::FlyoutBackdrop());
        panel = make_self<st::TilePanel>();
        auto p = panel.as<Controls::Panel>();
        Media::Animation::TransitionCollection moves;
        moves.Append(Media::Animation::RepositionThemeTransition());
        if (st::g_options.animations) p.ChildrenTransitions(moves);
        TilesHost().Child(p);

        // grab the header to move the whole group
        auto h = Header();
        h.PointerPressed([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (!e.GetCurrentPoint(*this).Properties().IsLeftButtonPressed()) return;
            // the box itself eats its clicks, so this is the grip
            Finish(true);
            Header().CapturePointer(e.Pointer());
            if (auto m = StartMenu::Current()) m->DragPressed(*this, nullptr, group, e);
        });
        h.PointerMoved([](auto&&, Input::PointerRoutedEventArgs const& e) { if (auto m = StartMenu::Current()) m->DragMoved(e); });
        h.PointerReleased([this](auto&&, Input::PointerRoutedEventArgs const& e)
        {
            if (auto m = StartMenu::Current()) m->DragReleased(e);
            Header().ReleasePointerCaptures();
        });
        h.PointerCaptureLost([](auto&&, auto&&) { if (auto m = StartMenu::Current()) m->DragLost(); });
    }

    void TileGroupControl::Attach(st::GroupPtr const& g)
    {
        group = g;
        panel->group = g;
        ShowTitle(false);
        Dress();
    }

    void TileGroupControl::Dress()
    {
        auto& s = st::g_skin;
        double r = st::g_options.Radius(), box = st::g_options.round ? 3 : 0;
        Root().RowDefinitions().GetAt(0).Height(GridLengthHelper::FromPixels(s.groupRow));
        Header().Margin(s.groupHeader);
        HeaderPlate().CornerRadius({ r, r, r, r });
        TitleBox().CornerRadius({ box, box, box, box });
        TitleBox().Margin(s.titleBox);
        TitleBox().Padding(s.titlePadding);
        TitleBox().FontSize(s.title);
        if (st::g_options.Win10())
        {
            TitleBox().FontFamily(Media::FontFamily(L"Segoe UI"));
            TitleBox().FontWeight(Microsoft::UI::Text::FontWeights::Normal());
        }
        else
        {
            TitleBox().ClearValue(Controls::Control::FontFamilyProperty());
            TitleBox().ClearValue(Controls::Control::FontWeightProperty());
        }
        st::DressMenu(GroupMenu());
    }

    void TileGroupControl::ShowTitle(bool over)
    {
        TitleBox().Text(group->name);
        TitleBox().PlaceholderText(over ? st::Tr(L"Name group") : hstring());
        VisualStateManager::GoToState(TitleBox(), over ? L"PointerOver" : L"Normal", false);
        Gripper().Opacity(over ? 1 : 0);
    }

    void TileGroupControl::Header_PointerEntered(Object const&, Input::PointerRoutedEventArgs const&) { if (!editing) ShowTitle(true); }
    void TileGroupControl::Header_PointerExited(Object const&, Input::PointerRoutedEventArgs const&) { if (!editing) ShowTitle(false); }

    void TileGroupControl::Header_Tapped(Object const&, Input::TappedRoutedEventArgs const& e)
    {
        e.Handled(true);
        if (editing) return;
        ShowTitle(true);
        editing = true;
        HeaderPlate().Opacity(1);
        TitleBox().IsHitTestVisible(true);
        TitleBox().IsTabStop(true);
        TitleBox().Focus(FocusState::Pointer);
        TitleBox().Select((int)group->name.size(), 0);
    }

    // empty space doesnt take the focus, so the box wouldnt notice by itself
    void TileGroupControl::Clicked(DependencyObject what)
    {
        if (!editing) return;
        for (; what; what = Media::VisualTreeHelper::GetParent(what)) if (what == Header()) return;
        Finish(true);
    }

    void TileGroupControl::Finish(bool save)
    {
        if (!editing) return;
        editing = false;
        std::wstring name(TitleBox().Text());
        bool changed = save && name != group->name;
        if (changed) group->name = name;
        HeaderPlate().Opacity(0);
        TitleBox().IsHitTestVisible(false);
        // no clean way to drop focus, this does it
        TitleBox().IsEnabled(false);
        TitleBox().IsEnabled(true);
        TitleBox().IsTabStop(false);
        ShowTitle(false);
        if (changed) if (auto m = StartMenu::Current()) m->TilesChanged();
    }

    void TileGroupControl::TitleBox_KeyDown(Object const&, Input::KeyRoutedEventArgs const& e)
    {
        if (e.Key() != Windows::System::VirtualKey::Enter && e.Key() != Windows::System::VirtualKey::Escape) return;
        e.Handled(true);
        Finish(e.Key() == Windows::System::VirtualKey::Enter);
    }

    void TileGroupControl::UnpinGroup_Click(Object const&, RoutedEventArgs const&) { if (auto m = StartMenu::Current()) m->UnpinGroup(group); }
    void TileGroupControl::TitleBox_LostFocus(Object const&, RoutedEventArgs const&) { Finish(true); }
}
