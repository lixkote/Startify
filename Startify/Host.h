#pragma once
#include "Core.h"

namespace winrt::Startify::implementation { struct StartMenu; }

namespace st
{
    struct App;

    // the window, explorer hook, monitors, open and close
    class Host
    {
    public:
        static Host& Get();

        void Start(bool show);
        void Toggle();
        void Close(bool now);
        void Place();
        void Cut();
        void SettingsChanged();
        void OpenSettings();
        bool AddGif(std::wstring const& file);
        std::vector<std::shared_ptr<App>> Apps();
        void Exit();
        void Search(wchar_t c);
        bool keepOpen = false;

    private:
        enum class State { Hidden, Opening, Open, Closing };
        mux::Window window{ nullptr }, settings{ nullptr };
        winrt::com_ptr<winrt::Startify::implementation::StartMenu> menu;
        winrt::Microsoft::UI::Dispatching::DispatcherQueue ui{ nullptr };
        HWND hwnd = nullptr;
        State state = State::Hidden;
        int run = 0;
        RECT visible{};         // the menu, in the window
        bool sliding = false;
        HMONITOR early = nullptr;      // someone wanted it before it was ready
        bool ready = false;
        HMONITOR monitor = nullptr;
        ULONGLONG lostFocusAt = 0;
        bool lostFocusToClick = false;
        winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer focusTimer{ nullptr };
        int focusTicks = 0;
        UINT toggleMsg = 0, taskbarMsg = 0;

        void ShellToggle(bool keyboard);
        void Open(HMONITOR where);
        bool DismissSearch(HMONITOR where);
        bool waiting = false, searchStuck = false;
        void HideNow();
        void Deactivated();
        void LostFocus();
        void WatchFocus();
        void Hook();
        void WatchApps();
        static HMONITOR PickMonitor(bool keyboard);
        static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR self);
    };

    // acrylic with our own tint, the stock one has no knobs
    struct MenuAcrylic : muxm::SystemBackdropT<MenuAcrylic>
    {
        void Tint(bool light, bool accent, winrt::Windows::UI::Color accentColor, bool win10);
        void OnTargetConnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root);
        void OnTargetDisconnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target);

    private:
        winrt::Microsoft::UI::Composition::SystemBackdrops::DesktopAcrylicController controller{ nullptr };
        winrt::Microsoft::UI::Composition::SystemBackdrops::SystemBackdropConfiguration config;
        winrt::Windows::UI::Color tint{ 255, 0x20, 0x20, 0x20 }, fallback{ 255, 0x1C, 0x1C, 0x1C };
        float opacity = 0.5f, luminosity = 0.96f;
        bool light = false;
        void Apply();
    };

    // for menus. one for all of them, submenus come as more targets
    struct FlyoutAcrylic : muxm::SystemBackdropT<FlyoutAcrylic>
    {
        static inline bool light = false;
        void OnTargetConnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root);
        void OnTargetDisconnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target);

    private:
        std::map<void*, winrt::Microsoft::UI::Composition::SystemBackdrops::DesktopAcrylicController> all;
    };

    // makes the window itself see through
    struct ClearBackdrop : muxm::SystemBackdropT<ClearBackdrop>
    {
        void OnTargetConnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root);
        void OnTargetDisconnected(winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop const& target);
    };
}
