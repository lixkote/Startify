#pragma once
#include "StartMenu.g.h"
#include "AppItem.h"
#include "Apps.h"
#include "Core.h"
#include "Host.h"
#include "Panels.h"
#include "Surface.h"
#include "TileControl.xaml.h"
#include "TileGroupControl.xaml.h"

namespace winrt::Startify::implementation
{
    struct StartMenu : StartMenuT<StartMenu>
    {
        static StartMenu* Current() { return current; }

        void InitializeComponent();
        ~StartMenu() { current = nullptr; }

        // ---- for the host
        struct Area { double left, top, right, bottom; };
        std::function<void()> resizeStarted, resizeFinished;
        // where the taskbar sits, the menu sticks to the same side
        st::Edge edge = st::Edge::Bottom;
        Area Layout(double hostWidth, double hostHeight);
        void ApplyLook(st::Look const& l);
        void ApplySettings();
        void AnimateOpen(std::function<void()> done);
        void AnimateClose(std::function<void()> done);
        void Opened();
        void Closed();
        void ReloadApps();
        bool Resizing() const { return resizing; }

        // ---- for tiles
        void Launch(std::wstring const& path, std::wstring const& aumid, bool admin);
        void ShowLocation(std::wstring const& path);
        void FillMore(std::wstring const& path, std::wstring const& family, std::wstring const& aumid, mux::Controls::MenuFlyoutItem const& taskbar, mux::Controls::FontIcon const& icon,
            mux::UIElement const& admin, mux::UIElement const& location, mux::UIElement const& settings, mux::UIElement const& review);
        void OpenPlace(std::wstring const& target);
        void Uninstall(std::wstring const& name, std::wstring const& family, mux::FrameworkElement const& at);
        void Unpin(st::TilePtr const& t);
        void PinLast(st::App const& app);
        // first app list is there, icons too
        bool listReady = false;
        std::function<void()> listShown;
        void SystemPins(std::vector<std::wstring> const& added, std::vector<std::wstring> const& removed);
        void UnpinGroup(st::GroupPtr const& g);
        bool AddGif(std::wstring const& file);
        std::vector<st::AppPtr> const& Apps() const { return apps; }
        void TilesChanged();
        void DragPressed(mux::FrameworkElement const& what, st::TilePtr const& t, st::GroupPtr const& g, mux::Input::PointerRoutedEventArgs const& e);
        void DragMoved(mux::Input::PointerRoutedEventArgs const& e);
        void DragReleased(mux::Input::PointerRoutedEventArgs const& e);
        void DragLost();
        bool Dragging() const { return dragging; }
        std::vector<TileControl*> AllTiles() const
        {
            std::vector<TileControl*> all;
            for (auto& [k, c] : tiles) all.push_back(c.get());
            return all;
        }

        // ---- xaml
        void AppList_ItemClick(Object const&, mux::Controls::ItemClickEventArgs const&);
        void AppList_ContextRequested(mux::UIElement const&, mux::Input::ContextRequestedEventArgs const&);
        void AppList_DragItemsStarting(Object const&, mux::Controls::DragItemsStartingEventArgs const&);
        void AppList_DragItemsCompleted(mux::Controls::ListViewBase const&, mux::Controls::DragItemsCompletedEventArgs const&);
        void LetterArea_Tapped(Object const&, mux::Input::TappedRoutedEventArgs const&);
        void TilesArea_DragOver(Object const&, mux::DragEventArgs const&);
        void TilesArea_Drop(Object const&, mux::DragEventArgs const&);
        void Hamburger_Click(Object const&, mux::RoutedEventArgs const&);
        void Views_SelectionChanged(mux::Controls::NavigationView const&, mux::Controls::NavigationViewSelectionChangedEventArgs const&);
        void Views_ItemInvoked(mux::Controls::NavigationView const&, mux::Controls::NavigationViewItemInvokedEventArgs const&);
        void Place_Click(Object const&, mux::RoutedEventArgs const&);
        void Pin_Click(Object const&, mux::RoutedEventArgs const&);
        void Admin_Click(Object const&, mux::RoutedEventArgs const&);
        void Taskbar_Click(Object const&, mux::RoutedEventArgs const&);
        void Review_Click(Object const&, mux::RoutedEventArgs const&);
        void AppSettings_Click(Object const&, mux::RoutedEventArgs const&);
        void PowerMenu_Opening(Object const&, Object const&);
        void Location_Click(Object const&, mux::RoutedEventArgs const&);
        void Uninstall_Click(Object const&, mux::RoutedEventArgs const&);
        void OpenSettings_Click(Object const&, mux::RoutedEventArgs const&);
        void Exit_Click(Object const&, mux::RoutedEventArgs const&);
        void Account_Click(Object const&, mux::RoutedEventArgs const&);
        void Lock_Click(Object const&, mux::RoutedEventArgs const&);
        void SignOut_Click(Object const&, mux::RoutedEventArgs const&);
        void Sleep_Click(Object const&, mux::RoutedEventArgs const&);
        void Hibernate_Click(Object const&, mux::RoutedEventArgs const&);
        void Shutdown_Click(Object const&, mux::RoutedEventArgs const&);
        void Restart_Click(Object const&, mux::RoutedEventArgs const&);

    private:
        inline static StartMenu* current = nullptr;

        // size
        double hostW = 1280, hostH = 720, height = 640;
        int columns = 1;
        bool docked = false, showList = true, showTiles = true, resizing = false, resizeDirty = false;
        winrt::event_token resizeFrame{};
        st::Look look;
        com_ptr<st::MenuAcrylic> acrylic;
        // the bar can be at the bottom, then everything moves left by its width
        static constexpr double BarHeight = 64, BarStep = 40;
        bool bottomBar = false;
        int barButtons = 1;
        double Bar() const { return bottomBar ? 0 : 48; }
        void ApplyBar();
        double TilesLeft() const { return Bar() + (showList ? st::g_skin.tilesLeft : 18); }
        std::wstring dressed;       // theme thats on now
        void Dress();
        void DressMenus();
        // hidden app list: the bar switches between tiles and apps
        bool views = false, appsView = false;
        void PickView();
        void SwitchView(bool toApps);
        void AnimateWidth(double from, double left);
        mux::Media::Animation::Storyboard widthAnimation{ nullptr };
        bool TilesVisible() const;
        double WidthWith(int cols) const;
        bool Sideways() const { return edge == st::Edge::Left || edge == st::Edge::Right; }
        double Away() const;
        void PlaceGrips();
        std::optional<st::Edge> gripsFor;
        void HookGrip(mux::Controls::Border const& grip, bool x, bool y);

        // apps
        std::vector<st::AppPtr> apps;
        st::Usage usage;
        bool loading = false, reloadAgain = false, appsStale = false;
        wf::Collections::IObservableVector<Object> rows{ nullptr };
        std::map<std::wstring, Startify::AppItem> headers;
        Startify::AppItem recentHeader{ nullptr };
        mux::FrameworkElement pickedRow{ nullptr };
        st::AppPtr picked;          // context menu or drag
        void BuildRows();
        void WaitForIcons();
        mux::DispatcherTimer iconTimer{ nullptr };
        Startify::AppItem Row(int kind, st::AppPtr const& app, std::wstring const& title);
        void ToggleFolder(com_ptr<AppItem> const& item);
        void ShowLetters(bool on);
        void Zoom(bool letters);
        int zoomRun = 0;

        // tiles
        st::TileStore store;
        com_ptr<st::GroupsPanel> board;
        std::shared_ptr<st::Surface> surface;
        std::vector<com_ptr<TileGroupControl>> groups;
        std::map<st::Tile*, com_ptr<TileControl>> tiles;
        void RebuildTiles();
        void RefreshLive();
        bool liveBusy = false;
        mux::DispatcherTimer liveTimer;

        // dragging, by hand so the rest can move out of the way
        mux::FrameworkElement dragged{ nullptr };
        st::TilePtr dragTile;
        st::GroupPtr dragGroup;
        wf::Point dragStart{}, dragPointer{};     // start on the board, pointer in the visible part
        int dropAt = -1;
        mux::DispatcherTimer dragTimer;
        void DragUpdate();
        void DragScroll();
        bool dragging = false, draggingApp = false;
        TileGroupControl* ControlOf(st::GroupPtr const& g);
        TileGroupControl* GroupAt(wf::Point p, TileGroupControl* skip);
        int IndexIn(TileGroupControl* g, wf::Point p, int skip);
        void Raise(int z);
        void CancelDrag();

        void OpenRail(bool on);
        void FoldRail();
        bool railOpen = false;
        mux::Media::Animation::Storyboard slide{ nullptr }, railAnimation{ nullptr };
        void Slide(double from, double to, bool out, std::function<void()> done);
        void LoadUser();
    };
}

namespace winrt::Startify::factory_implementation
{
    struct StartMenu : StartMenuT<StartMenu, implementation::StartMenu> {};
}
