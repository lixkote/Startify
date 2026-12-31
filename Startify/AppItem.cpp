#include "pch.h"
#include "Core.h"
#include "AppItem.h"
#if __has_include("AppItem.g.cpp")
#include "AppItem.g.cpp"
#endif
#if __has_include("AppTemplateSelector.g.cpp")
#include "AppTemplateSelector.g.cpp"
#endif

namespace winrt::Startify::implementation
{
    mux::Media::Brush AppItem::Plate() const
    {
        if (!st::g_options.Win10() || !st::g_options.coloring || !st::g_options.autoColor) return nullptr;
        // icon colored ones would be a mess here
        st::Tile any;
        return mux::Media::SolidColorBrush(st::Same(st::g_options.tileColor, L"Icon") ? st::g_options.paint : *st::PaintOf(any));
    }
}
