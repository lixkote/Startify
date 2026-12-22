#pragma once
#include "Model.h"

namespace st
{
    struct LiveData
    {
        std::wstring badge;
        std::vector<TileContent> content;
    };

    // background thread. aumid (lowercase) -> whats in wpndatabase.db for it
    std::map<std::wstring, LiveData> ReadLiveTiles(std::vector<std::wstring> const& aumids);

    // draws adaptive tile xml and flips through the queue like w10 did
    struct LiveView : muxc::GridT<LiveView>
    {
        LiveView();
        // show app name, name sits on a picture
        std::function<void(bool, bool)> pageShown;
        bool Show(std::vector<TileContent> const& queue, TileSize size);
        void Play(bool on);

    private:
        struct Page
        {
            std::function<mux::FrameworkElement()> build;
            bool showName = true, onImage = false;
        };
        std::vector<Page> pages;
        size_t index = 0;
        bool playing = false;
        mux::FrameworkElement current{ nullptr };
        mux::DispatcherTimer timer;
        void Present(bool animate);
        void UpdateTimer();
    };
}
