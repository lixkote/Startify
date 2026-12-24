#pragma once

namespace st
{
    // Settings.cfg, same key=value file as always
    class Config
    {
    public:
        static Config& Get();

        std::wstring Text(std::wstring_view key) const;
        bool Flag(std::wstring_view key) const;
        double Number(std::wstring_view key) const;
        // ids split with |, nothing in windows can have that in a name
        std::set<std::wstring> Hidden() const;
        std::wstring AppList() const;   // Visible, Hidden (behind a button like w10) or Off
        void Set(std::vector<std::pair<std::wstring, std::wstring>> const& changes);
        void Load();

    private:
        std::vector<std::pair<std::wstring, std::wstring>> values;
        void Save() const;
    };

    // everything we take from windows settings
    struct Look
    {
        bool light = false;
        bool accent = false;
        bool transparency = true;
        bool centered = true;
        bool trackApps = true;
        winrt::Windows::UI::Color accentDark{ 255, 0, 62, 146 };

        static Look Read();
        bool operator==(Look const&) const = default;
    };

    // calls back on the ui thread, once per burst
    void WatchLook(winrt::Microsoft::UI::Dispatching::DispatcherQueue const& ui, std::function<void()> changed);

    std::filesystem::path UserFolder();      // %userprofile%\Startify
    std::filesystem::path CacheFolder();     // %localappdata%\Startify
    std::filesystem::path ExeFolder();
    std::wstring ReadFile(std::filesystem::path const& file);
    bool WriteFile(std::filesystem::path const& file, std::wstring_view text);

    // english in, polish out on polish windows
    winrt::hstring Tr(std::wstring_view english);
    // the stock one turns gray whenever xaml thinks we are inactive
    muxm::SystemBackdrop FlyoutBackdrop();
    enum class Edge { Bottom, Top, Left, Right };
    Edge TaskbarEdge(HMONITOR monitor);
    void TranslateMenu(wf::Collections::IVector<muxc::MenuFlyoutItemBase> const& items);
    void TranslateTree(Object const& element);

    void Log(std::wstring_view text);
    void LogError(std::wstring_view where);  // only inside a catch
    bool Same(std::wstring_view a, std::wstring_view b);
    std::wstring Lower(std::wstring_view s);
}
