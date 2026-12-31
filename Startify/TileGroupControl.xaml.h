#pragma once
#include "TileGroupControl.g.h"
#include "Panels.h"

namespace winrt::Startify::implementation
{
    struct TileGroupControl : TileGroupControlT<TileGroupControl>
    {
        st::GroupPtr group;
        com_ptr<st::TilePanel> panel;

        void InitializeComponent();
        void Attach(st::GroupPtr const& g);
        void Dress();
        void Clicked(mux::DependencyObject what);       // anything in the menu

        void Header_PointerEntered(Object const&, mux::Input::PointerRoutedEventArgs const&);
        void Header_PointerExited(Object const&, mux::Input::PointerRoutedEventArgs const&);
        void Header_Tapped(Object const&, mux::Input::TappedRoutedEventArgs const&);
        void TitleBox_KeyDown(Object const&, mux::Input::KeyRoutedEventArgs const&);
        void UnpinGroup_Click(Object const&, mux::RoutedEventArgs const&);
        void TitleBox_LostFocus(Object const&, mux::RoutedEventArgs const&);

    private:
        bool editing = false;
        void ShowTitle(bool over);
        void Finish(bool save);
    };
}

namespace winrt::Startify::factory_implementation
{
    struct TileGroupControl : TileGroupControlT<TileGroupControl, implementation::TileGroupControl> {};
}
