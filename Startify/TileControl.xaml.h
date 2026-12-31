#pragma once
#include "TileControl.g.h"
#include "Live.h"
#include "Panels.h"
#include "Hover.h"

namespace winrt::Startify::implementation
{
    struct TileControl : TileControlT<TileControl>
    {
        st::TilePtr tile;
        std::shared_ptr<st::hover::Fx> fx;

        void InitializeComponent();
        void Attach(st::TilePtr const& t);
        void RefreshSize();
        void RefreshLive();
        void RefreshBadge();
        void RefreshIcon();
        void Dress();       // corners and fonts of the theme
        void Repaint();
        bool Painted() const { return painted; }
        void PlayLive(bool on);
        bool IsPointerOver() const { return over; }
        bool Animated() const { return gif && gif.IsAnimatedBitmap(); }
        void Swallow() { swallow = true; }

        void Plate_Click(Object const&, mux::RoutedEventArgs const&);
        void TileMenu_Opening(Object const&, Object const&);
        void Color_Click(Object const&, mux::RoutedEventArgs const&);
        void Unpin_Click(Object const&, mux::RoutedEventArgs const&);
        void Size_Click(Object const&, mux::RoutedEventArgs const&);
        void LiveToggle_Click(Object const&, mux::RoutedEventArgs const&);
        void Admin_Click(Object const&, mux::RoutedEventArgs const&);
        void Location_Click(Object const&, mux::RoutedEventArgs const&);
        void Taskbar_Click(Object const&, mux::RoutedEventArgs const&);
        void Review_Click(Object const&, mux::RoutedEventArgs const&);
        void AppSettings_Click(Object const&, mux::RoutedEventArgs const&);
        void Uninstall_Click(Object const&, mux::RoutedEventArgs const&);

    private:
        com_ptr<st::LiveView> live;
        mux::Media::Imaging::BitmapImage gif{ nullptr };
        bool playing = false;
        void LoadGif();
        void PlayGif();
        bool painted = false;
        bool swallow = false, pressed = false, over = false;
    };
}

namespace winrt::Startify::factory_implementation
{
    struct TileControl : TileControlT<TileControl, implementation::TileControl> {};
}
