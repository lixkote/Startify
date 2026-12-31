#pragma once
#include "SettingsPage.g.h"

namespace winrt::Startify::implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage>
    {
        void InitializeComponent();
        void HideCard_Expanding(mux::Controls::Expander const&, mux::Controls::ExpanderExpandingEventArgs const&);
        void HideSearch_TextChanged(Object const&, mux::Controls::TextChangedEventArgs const&);
        void ColorButton_Click(Object const&, mux::RoutedEventArgs const&);
        void ClearSlider_ValueChanged(Object const&, mux::Controls::Primitives::RangeBaseValueChangedEventArgs const&);
        void Tabs_SelectionChanged(mux::Controls::SelectorBar const&, mux::Controls::SelectorBarSelectionChangedEventArgs const&);
        void AddGif_Click(Object const&, mux::RoutedEventArgs const&);

    private:
        mux::DispatcherTimer clearTimer{ nullptr };
        void Fill();        // what the file says -> the controls
    };
}

namespace winrt::Startify::factory_implementation
{
    struct SettingsPage : SettingsPageT<SettingsPage, implementation::SettingsPage> {};
}
