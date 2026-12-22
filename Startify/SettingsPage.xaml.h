#pragma once
#include "SettingsPage.g.h"

namespace winrt::Startify::implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage>
    {
        void InitializeComponent();
        void HideCard_Expanding(mux::Controls::Expander const&, mux::Controls::ExpanderExpandingEventArgs const&);
        void HideSearch_TextChanged(Object const&, mux::Controls::TextChangedEventArgs const&);
        void AddGif_Click(Object const&, mux::RoutedEventArgs const&);
    };
}

namespace winrt::Startify::factory_implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage, implementation::SettingsPage> {};
}
