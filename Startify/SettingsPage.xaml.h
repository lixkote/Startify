#pragma once
#include "SettingsPage.g.h"

namespace winrt::Startify::implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage>
    {
        void InitializeComponent();
        void AddGif_Click(Object const&, mux::RoutedEventArgs const&);
    };
}

namespace winrt::Startify::factory_implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage, implementation::SettingsPage> {};
}
