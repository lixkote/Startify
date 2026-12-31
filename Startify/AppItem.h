#pragma once
#include "AppItem.g.h"
#include "AppTemplateSelector.g.h"
#include "Panels.h"

namespace winrt::Startify::implementation
{
    struct AppItem : AppItemT<AppItem>
    {
        enum { HeaderKind, AppKind, FolderKind, ChildKind };

        st::AppPtr app;
        hstring title;
        int kind = HeaderKind;
        bool open = false;

        hstring Title() const { return title; }
        hstring Chevron() const { return open ? L"\uE70E" : L"\uE70D"; }
        int32_t Kind() const { return kind; }
        mux::Media::ImageSource Icon() const { return app ? app->icon : nullptr; }

        mux::Media::FontFamily Font() const { return mux::Media::FontFamily(st::g_skin.font); }
        double TextSize() const { return st::g_skin.text; }
        double RowHeight() const { return kind == HeaderKind ? st::g_skin.header : kind == FolderKind ? st::g_skin.folder : st::g_skin.row; }
        double PlateSize() const { return st::g_skin.plate; }
        // w10 had a colored square under every icon
        mux::Media::Brush Plate() const;
        mux::Thickness TextMargin() const { return kind == HeaderKind ? st::g_skin.headerText : kind == ChildKind ? st::g_skin.childName : st::g_skin.name; }
        mux::Thickness IconMargin() const { return kind == ChildKind ? st::g_skin.childIcon : st::g_skin.icon; }
        mux::Thickness ChevronMargin() const { return st::g_skin.chevron; }

        winrt::event_token PropertyChanged(mux::Data::PropertyChangedEventHandler const& h) { return changed.add(h); }
        void PropertyChanged(winrt::event_token const& t) noexcept { changed.remove(t); }
        void Raise(std::wstring_view name) { changed(*this, mux::Data::PropertyChangedEventArgs(name)); }

    private:
        winrt::event<mux::Data::PropertyChangedEventHandler> changed;
    };

    struct AppTemplateSelector : AppTemplateSelectorT<AppTemplateSelector>
    {
        mux::DataTemplate Header() { return t[0]; }
        void Header(mux::DataTemplate const& v) { t[0] = v; }
        mux::DataTemplate App() { return t[1]; }
        void App(mux::DataTemplate const& v) { t[1] = v; }
        mux::DataTemplate Folder() { return t[2]; }
        void Folder(mux::DataTemplate const& v) { t[2] = v; }
        mux::DataTemplate Child() { return t[3]; }
        void Child(mux::DataTemplate const& v) { t[3] = v; }

        mux::DataTemplate SelectTemplateCore(Object const& item) { return Pick(item); }
        mux::DataTemplate SelectTemplateCore(Object const& item, mux::DependencyObject const&) { return Pick(item); }

    private:
        mux::DataTemplate t[4]{ nullptr, nullptr, nullptr, nullptr };
        mux::DataTemplate Pick(Object const& item)
        {
            auto a = item.try_as<Startify::AppItem>();
            return t[a ? a.Kind() : 0];
        }
    };
}

namespace winrt::Startify::factory_implementation
{
    struct AppTemplateSelector : AppTemplateSelectorT<AppTemplateSelector, implementation::AppTemplateSelector> {};
}
