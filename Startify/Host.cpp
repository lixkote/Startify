#include "pch.h"
#include <DispatcherQueue.h>
#include "Host.h"
#include "Flyouts.h"
#include "StartMenu.xaml.h"
#include "SettingsPage.xaml.h"
#include "../Hook/StartifyHook.h"
#pragma comment(lib, "CoreMessaging.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Dwmapi.lib")
#pragma comment(lib, "Shlwapi.lib")

using namespace winrt::Microsoft::UI::Composition;
using winrt::Startify::implementation::StartMenu;

namespace st
{
    // ---- backdrops

    static winrt::Windows::UI::Composition::Compositor SystemCompositor()
    {
        static winrt::Windows::System::DispatcherQueueController queue{ nullptr };
        if (!queue && !winrt::Windows::System::DispatcherQueue::GetForCurrentThread())
        {
            DispatcherQueueOptions o{ sizeof(o), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
            winrt::check_hresult(CreateDispatcherQueueController(o, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(queue))));
        }
        static winrt::Windows::UI::Composition::Compositor c;
        return c;
    }

    void ClearBackdrop::OnTargetConnected(ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root)
    {
        muxm::SystemBackdropT<ClearBackdrop>::OnTargetConnected(target, root);
        target.SystemBackdrop(SystemCompositor().CreateColorBrush({ 0, 255, 255, 255 }));
    }

    void ClearBackdrop::OnTargetDisconnected(ICompositionSupportsSystemBackdrop const& target)
    {
        muxm::SystemBackdropT<ClearBackdrop>::OnTargetDisconnected(target);
        target.SystemBackdrop(nullptr);
    }

    void MenuAcrylic::Tint(bool l, bool accent, winrt::Windows::UI::Color c, bool win10)
    {
        light = l && !accent;
        if (accent)
        {
            tint = fallback = c;
            opacity = luminosity = 0.8f;
        }
        else if (l)
        {
            tint = { 255, 0xF3, 0xF3, 0xF3 };
            fallback = { 255, 0xEE, 0xEE, 0xEE };
            opacity = 0;
            luminosity = 0.9f;
        }
        else if (win10)
        {
            tint = { 255, 0x10, 0x10, 0x10 };
            fallback = { 255, 0x1F, 0x1F, 0x1F };
            opacity = 0.7f;
            luminosity = 0.85f;
        }
        else
        {
            tint = { 255, 0x20, 0x20, 0x20 };
            fallback = { 255, 0x1C, 0x1C, 0x1C };
            opacity = 0.5f;
            luminosity = 0.96f;
        }
        Apply();
    }

    void MenuAcrylic::Apply()
    {
        if (!controller) return;
        config.Theme(light ? SystemBackdrops::SystemBackdropTheme::Light : SystemBackdrops::SystemBackdropTheme::Dark);
        controller.TintColor(tint);
        controller.FallbackColor(fallback);
        controller.TintOpacity(opacity);
        controller.LuminosityOpacity(luminosity);
    }

    void MenuAcrylic::OnTargetConnected(ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root)
    {
        muxm::SystemBackdropT<MenuAcrylic>::OnTargetConnected(target, root);
        SystemCompositor();
        controller = SystemBackdrops::DesktopAcrylicController();
        // never the greyed out inactive look
        config.IsInputActive(true);
        controller.SetSystemBackdropConfiguration(config);
        Apply();
        controller.AddSystemBackdropTarget(target);
    }

    void MenuAcrylic::OnTargetDisconnected(ICompositionSupportsSystemBackdrop const& target)
    {
        muxm::SystemBackdropT<MenuAcrylic>::OnTargetDisconnected(target);
        if (!controller) return;
        controller.RemoveSystemBackdropTarget(target);
        controller.Close();
        controller = nullptr;
    }

    void FlyoutAcrylic::OnTargetConnected(ICompositionSupportsSystemBackdrop const& target, mux::XamlRoot const& root)
    {
        muxm::SystemBackdropT<FlyoutAcrylic>::OnTargetConnected(target, root);
        SystemCompositor();
        SystemBackdrops::SystemBackdropConfiguration config;
        config.IsInputActive(true);
        config.Theme(light ? SystemBackdrops::SystemBackdropTheme::Light : SystemBackdrops::SystemBackdropTheme::Dark);
        SystemBackdrops::DesktopAcrylicController c;
        c.SetSystemBackdropConfiguration(config);
        BYTE v = light ? 0xF9 : 0x20;
        c.TintColor({ 255, v, v, v });
        c.FallbackColor({ 255, v, v, v });
        c.TintOpacity(light ? 0.0f : 0.5f);
        c.LuminosityOpacity(light ? 0.85f : 0.9f);
        c.AddSystemBackdropTarget(target);
        all.insert_or_assign(winrt::get_abi(target), c);
    }

    void FlyoutAcrylic::OnTargetDisconnected(ICompositionSupportsSystemBackdrop const& target)
    {
        muxm::SystemBackdropT<FlyoutAcrylic>::OnTargetDisconnected(target);
        auto it = all.find(winrt::get_abi(target));
        if (it == all.end()) return;
        it->second.RemoveSystemBackdropTarget(target);
        it->second.Close();
        all.erase(it);
    }

    muxm::SystemBackdrop FlyoutBackdrop()
    {
        static muxm::SystemBackdrop b = winrt::make<FlyoutAcrylic>();
        return b;
    }

    // ---- window

    static bool Replacing();

    Host& Host::Get() { static Host* h = new Host; return *h; }

    static HWND HandleOf(mux::Window const& w)
    {
        HWND h = nullptr;
        winrt::check_hresult(w.as<IWindowNative>()->get_WindowHandle(&h));
        return h;
    }

    // same trick winuiex does
    static void SeeThrough(HWND h)
    {
        MARGINS m{};
        DwmExtendFrameIntoClientArea(h, &m);
        DWM_BLURBEHIND b{};
        b.dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION;
        b.fEnable = TRUE;
        b.hRgnBlur = CreateRectRgn(-2, -2, -1, -1);
        DwmEnableBlurBehindWindow(h, &b);
        DeleteObject(b.hRgnBlur);
    }

    void Host::Start(bool show)
    {
        ui = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
        window = mux::Window();
        window.Title(L"Startify");
        window.SystemBackdrop(winrt::make<ClearBackdrop>());
        hwnd = HandleOf(window);
        SetIconThread(ui, std::max(96u, GetDpiForSystem()) / 96.0);

        auto p = winrt::Microsoft::UI::Windowing::OverlappedPresenter::Create();
        p.SetBorderAndTitleBar(false, false);
        p.IsResizable(false);
        p.IsMinimizable(false);
        p.IsMaximizable(false);
        window.AppWindow().SetPresenter(p);
        window.AppWindow().IsShownInSwitchers(false);
        SetWindowLongPtrW(hwnd, GWL_STYLE, (GetWindowLongPtrW(hwnd, GWL_STYLE) & ~(WS_OVERLAPPEDWINDOW | WS_DLGFRAME | WS_BORDER)) | WS_POPUP);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_TOOLWINDOW);
        BOOL on = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &on, sizeof(on));
        DWORD corners = DWMWCP_DONOTROUND, border = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
        SeeThrough(hwnd);

        toggleMsg = RegisterWindowMessageW(L"Startify.Toggle");
        taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
        // otherwise explorer couldnt reach us when startify runs as admin
        ChangeWindowMessageFilterEx(hwnd, toggleMsg, MSGFLT_ALLOW, nullptr);
        SetWindowSubclass(hwnd, Proc, 1, (DWORD_PTR)this);

        menu = winrt::make_self<StartMenu>();
        // a big region and not "no region", dwm redoes the whole window when it goes away and that blinks
        menu->resizeStarted = [this]
        {
            RECT r;
            GetWindowRect(hwnd, &r);
            SetWindowRgn(hwnd, CreateRectRgn(0, 0, r.right - r.left, r.bottom - r.top), FALSE);
        };
        menu->resizeFinished = [this]
        {
            // let xaml catch up first, then cut
            ui.TryEnqueue(winrt::Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [this] { Place(); Deactivated(); });
        };
        window.Content(menu.as<mux::UIElement>());
        monitor = PickMonitor(false);

        window.Activated([this](auto&&, mux::WindowActivatedEventArgs const& e)
        {
            if (e.WindowActivationState() == mux::WindowActivationState::Deactivated) Deactivated();
        });
        // xaml only builds everything once its shown, do that where nobody sees
        menu->Loaded([this, show](auto&&, auto&&)
        {
            if (ready) return;
            menu->listShown = [this, show]
            {
                ui.TryEnqueue(winrt::Microsoft::UI::Dispatching::DispatcherQueuePriority::Low, [this, show]
                {
                    if (ready) return;
                    ready = true;
                    ShowWindow(hwnd, SW_HIDE);
                    Place();
                    Log(L"ready");
                    if (show && !Replacing()) OpenSettings();
                    else if (show || early) Open(early ? early : PickMonitor(false));
                });
            };
            if (menu->listReady) menu->listShown();
        });
        SetWindowRgn(hwnd, CreateRectRgn(0, 0, 0, 0), FALSE);
        SetWindowPos(hwnd, nullptr, -20000, 0, 800, 800, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        window.AppWindow().Show(false);

        WatchLook(ui, [this]
        {
            menu->ApplyLook(Look::Read());
            Place();
        });
        WatchApps();
        WatchFocus();
        Hook();
        Flyouts::Get().Apply();
    }

    // the window covers the whole work area and never moves while its visible. what you see of it is cut out
    // with a region, so changing the size cant make the menu jump around
    void Host::Place()
    {
        if (!ready || menu->Resizing()) return;
        MONITORINFO info{ sizeof(info) };
        if (!GetMonitorInfoW(monitor, &info))
        {
            monitor = MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
            if (!GetMonitorInfoW(monitor, &info)) return;
        }
        RECT w = info.rcWork, now{};
        GetWindowRect(hwnd, &now);
        // twice, another dpi resizes the window by itself after the first one
        if (!EqualRect(&now, &w))
            for (int i = 0; i < 2; i++) SetWindowPos(hwnd, HWND_TOPMOST, w.left, w.top, w.right - w.left, w.bottom - w.top, SWP_NOACTIVATE);

        double s = std::max(96u, GetDpiForWindow(hwnd)) / 96.0;
        menu->edge = TaskbarEdge(monitor);
        auto a = menu->Layout((w.right - w.left) / s, (w.bottom - w.top) / s);
        visible = { (int)std::floor(a.left * s), (int)std::floor(a.top * s), (int)std::ceil(a.right * s), (int)std::ceil(a.bottom * s) };
        Cut();
    }

    // clicks next to the menu should go through, so the window gets cut to it.
    // while it slides the cut goes all the way to the taskbar, otherwise the corners get chopped off in the air
    void Host::Cut()
    {
        RECT w{}, r = visible;
        GetWindowRect(hwnd, &w);
        if (sliding)
            switch (menu->edge)
            {
            case Edge::Bottom: r.bottom = w.bottom - w.top; break;
            case Edge::Top: r.top = 0; break;
            case Edge::Left: r.left = 0; break;
            case Edge::Right: r.right = w.right - w.left; break;
            }
        // windows owns the region after this
        SetWindowRgn(hwnd, CreateRectRgnIndirect(&r), FALSE);
    }

    static std::wstring ClassOf(HWND h)
    {
        wchar_t name[64]{};
        if (h) GetClassNameW(h, name, 64);
        return name;
    }

    static bool IsTaskbar(std::wstring const& c) { return c == L"Shell_TrayWnd" || c == L"Shell_SecondaryTrayWnd"; }

    // button -> where the mouse is, win key -> where the active window is
    HMONITOR Host::PickMonitor(bool keyboard)
    {
        if (keyboard)
        {
            HWND active = GetForegroundWindow();
            std::wstring c = ClassOf(active);
            if (!c.empty() && c != L"Progman" && c != L"WorkerW" && !IsTaskbar(c)) return MonitorFromWindow(active, MONITOR_DEFAULTTONEAREST);
        }
        POINT p{};
        GetCursorPos(&p);
        return MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    }

    static bool Replacing() { return Config::Get().Flag(L"ReplaceStart"); }

    // the installer puts us in control panel. without it we do that ourselves, but only when there is no menu to get to the settings from
    static void ControlPanel(bool on)
    {
        static const std::wstring id = L"{5C1B7A52-3E0D-4F0A-9C36-7D1E5B0A41F3}", space = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\ControlPanel\\NameSpace\\" + id, cls = L"Software\\Classes\\CLSID\\" + id;
        HKEY there = nullptr;
        bool installed = RegOpenKeyExW(HKEY_LOCAL_MACHINE, space.c_str(), 0, KEY_READ, &there) == ERROR_SUCCESS;
        if (there) RegCloseKey(there);
        if (!on || installed)
        {
            RegDeleteTreeW(HKEY_CURRENT_USER, space.c_str());
            RegDeleteTreeW(HKEY_CURRENT_USER, cls.c_str());
            return;
        }
        auto put = [](std::wstring const& key, const wchar_t* name, std::wstring const& v) { RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2); };
        std::wstring exe = ExeFolder() / L"Startify.exe";
        put(cls, nullptr, L"Startify");
        put(cls, L"System.ApplicationName", L"Lixkote.Startify");
        put(cls, L"System.ControlPanel.Category", L"1");
        put(cls + L"\\DefaultIcon", nullptr, exe + L",0");
        put(cls + L"\\Shell\\Open\\Command", nullptr, L"\"" + exe + L"\" --settings");
        put(space, nullptr, L"Startify");
    }

    // StartifyButton.dll lives in explorer and keeps the taskbar button in sync with us
    static void ButtonState(bool open, HMONITOR where)
    {
        if (!Config::Get().Flag(L"AnimateStartButton")) return;
        if (HWND h = FindWindowExW(HWND_MESSAGE, nullptr, L"StartifyButton", nullptr)) PostMessageW(h, WM_APP, open, (LPARAM)where);
    }

    // ---- open and close

    void Host::Toggle()
    {
        // the exe still has to do something
        if (!Replacing()) { OpenSettings(); return; }
        if (state == State::Hidden || state == State::Closing) Open(PickMonitor(false));
        else Close(false);
    }

    // clicking the start button takes the focus from an open menu first and asks for start after that,
    // without this the menu would close and pop right back up
    void Host::ShellToggle(bool keyboard)
    {
        HMONITOR target = PickMonitor(keyboard);
        ULONGLONG ago = GetTickCount64() - lostFocusAt;
        bool closed = state == State::Hidden || state == State::Closing;
        // start on another monitor means "open it there", not "close"
        if (closed && target == monitor && ago < (lostFocusToClick ? 1500u : 300u))
        {
            lostFocusAt = 0;
            return;
        }
        if (!closed && (keyboard || target == monitor)) { Close(false); return; }
        if (!closed || state == State::Closing) HideNow();
        Open(target);
    }

    static HWND g_settings = nullptr;

    // flyouts are fine, but our settings are a normal window like any other
    static bool Ours(HWND h)
    {
        if (h && GetAncestor(h, GA_ROOT) == g_settings) return false;
        DWORD pid = 0;
        if (h) GetWindowThreadProcessId(h, &pid);
        return pid == GetCurrentProcessId();
    }

    static void TakeFocus(HWND h)
    {
        if (SetForegroundWindow(h) && GetForegroundWindow() == h) return;
        // explorer usually hands us the right to do this, alt trick for when it doesnt
        keybd_event(VK_MENU, 0x45, KEYEVENTF_EXTENDEDKEY, 0);
        keybd_event(VK_MENU, 0x45, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
        SetForegroundWindow(h);
    }

    // the window can be in front with the keyboard still on its empty frame, then typing goes nowhere
    static void KeysToMenu(HWND h)
    {
        HWND now = GetFocus(), xaml = FindWindowExW(h, nullptr, L"Microsoft.UI.Content.DesktopChildSiteBridge", nullptr);
        if (!xaml || GetForegroundWindow() != h || (now && now != h)) return;
        Log(L"keyboard was stuck on the frame");
        SetFocus(xaml);
    }

    // windows search, only when its on the screen
    static HWND SearchWindow()
    {
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Windows.UI.Core.CoreWindow", nullptr));)
        {
            DWORD cloaked = 0, pid = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (!IsWindowVisible(h) || cloaked) continue;
            GetWindowThreadProcessId(h, &pid);
            HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!p) continue;
            wchar_t name[MAX_PATH]{};
            DWORD n = MAX_PATH;
            QueryFullProcessImageNameW(p, 0, name, &n);
            CloseHandle(p);
            std::wstring exe = std::filesystem::path(name).filename();
            if (Same(exe, L"SearchHost.exe") || Same(exe, L"SearchApp.exe")) return h;
        }
        return nullptr;
    }

    static void Tap(std::vector<WORD> const& keys)
    {
        std::vector<INPUT> all;
        auto add = [&](WORD vk, DWORD up)
        {
            INPUT i{ INPUT_KEYBOARD };
            i.ki.wVk = vk;
            i.ki.dwFlags = up | (vk == VK_LWIN ? KEYEVENTF_EXTENDEDKEY : 0);
            all.push_back(i);
        };
        for (WORD k : keys) add(k, 0);
        for (auto k = keys.rbegin(); k != keys.rend(); k++) add(*k, KEYEVENTF_KEYUP);
        SendInput((UINT)all.size(), all.data(), sizeof(INPUT));
    }

    // search sits above every normal window, so it has to go before we come. the real menu gets this for free
    bool Host::DismissSearch(HMONITOR where)
    {
        if (searchStuck || state != State::Hidden || !SearchWindow()) return false;
        waiting = true;
        std::thread([this, where]
        {
            for (int i = 0; i < 2; i++)
            {
                HWND s = SearchWindow();
                if (!s) break;
                // esc when it has the focus, win+s hides it when it doesnt
                if (!i && GetForegroundWindow() == s) Tap({ VK_ESCAPE });
                else Tap({ VK_LWIN, 'S' });
                for (int ms = 0; ms < 400 && SearchWindow(); ms += 20) Sleep(20);
            }
            bool gone = !SearchWindow();
            if (!gone) Log(L"search didnt want to go");
            ui.TryEnqueue([this, where, gone]
            {
                waiting = false;
                searchStuck = !gone;
                Open(where);
                searchStuck = false;
            });
        }).detach();
        return true;
    }

    void Host::Open(HMONITOR where)
    {
        if (!ready) { early = where; return; }
        if (waiting || DismissSearch(where)) return;
        monitor = where;
        int mine = ++run;
        state = State::Opening;
        sliding = true;
        Place();
        ButtonState(true, where);
        ShowWindow(hwnd, SW_SHOW);
        menu->AnimateOpen([this, mine]
        {
            if (mine != run) return;
            sliding = false;
            Cut();
        });
        TakeFocus(hwnd);
        menu->Opened();
        state = State::Open;
        focusTicks = 0;
        focusTimer.Start();
    }

    // cuts off a running close animation too
    void Host::HideNow()
    {
        run++;
        if (state != State::Closing) ButtonState(false, monitor);
        ShowWindow(hwnd, SW_HIDE);
        state = State::Hidden;
        sliding = false;
        focusTimer.Stop();
        menu->Closed();
    }

    // run counts opens and closes so a quick double tap doesnt hide what was just opened
    void Host::Close(bool now)
    {
        if (state == State::Hidden) return;
        if (now) { HideNow(); return; }
        if (state == State::Closing) return;
        int mine = ++run;
        state = State::Closing;
        sliding = true;
        Cut();
        ButtonState(false, monitor);
        menu->AnimateClose([this, mine] { if (mine == run) HideNow(); });
    }

    void Host::Deactivated()
    {
        if (!ready || keepOpen || menu->Resizing()) return;
        if (state != State::Opening && state != State::Open) return;
        // flyouts live in their own windows, dont close because of them
        ui.TryEnqueue([this]
        {
            HWND active = GetForegroundWindow();
            // nobody has it for a moment while it goes from one window to another
            if (!active || Ours(active)) return;
            LostFocus();
        });
    }

    void Host::LostFocus()
    {
        if (keepOpen || menu->Resizing()) return;
        if (state != State::Opening && state != State::Open) return;
        lostFocusAt = GetTickCount64();
        POINT p{};
        GetCursorPos(&p);
        lostFocusToClick = IsTaskbar(ClassOf(GetAncestor(WindowFromPoint(p), GA_ROOT)));
        Close(false);
    }

    // xaml only tells when this one window loses focus. it says nothing when the focus was in our settings
    // or when we never got it, and then the menu just stayed there
    void Host::WatchFocus()
    {
        SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            [](HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) { Get().Deactivated(); }, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

        focusTimer = ui.CreateTimer();
        focusTimer.Interval(std::chrono::milliseconds(80));
        focusTimer.Tick([this](auto&&, auto&&)
        {
            if (state != State::Open) return;
            // had it once, so from now on its simple
            if (Ours(GetForegroundWindow()))
            {
                if (focusTicks < 1000) KeysToMenu(hwnd);
                focusTicks = 1000;
                return;
            }
            if (focusTicks >= 1000) { Deactivated(); return; }
            focusTicks = std::min(focusTicks + 1, 100);
            // windows didnt let us have the focus, ask a few more times
            if (focusTicks < 6) { TakeFocus(hwnd); return; }
            // still no luck, so at least any click outside closes it
            if (!((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000)) return;
            POINT p{};
            GetCursorPos(&p);
            if (!Ours(WindowFromPoint(p))) LostFocus();
        });
    }

    LRESULT CALLBACK Host::Proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
    {
        auto self = (Host*)data;
        if (msg == self->toggleMsg)
        {
            // win key and ctrl+esc come as method 1 with flag 8
            self->ShellToggle(w == 1 && (l & 8));
            return 0;
        }
        if (msg == self->taskbarMsg) self->Hook();
        switch (msg)
        {
        // no frame at all, otherwise theres a white line on the edge
        case WM_NCCALCSIZE:
            if (w) return 0;
            break;
        case WM_NCPAINT:
            return 0;
        case WM_NCACTIVATE:
            return DefWindowProcW(h, msg, w, -1);
        case WM_ERASEBKGND:
        {
            RECT r;
            GetClientRect(h, &r);
            FillRect((HDC)w, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
            return 1;
        }
        case WM_DWMCOMPOSITIONCHANGED:
            SeeThrough(h);
            break;
        case WM_SETTINGCHANGE:
            if (w == SPI_SETWORKAREA) self->ui.TryEnqueue([self] { self->Place(); });
            break;
        // typed before xaml got the keyboard
        case WM_CHAR:
            if (w > L' ' && (self->state == State::Opening || self->state == State::Open)) { self->Search((wchar_t)w); return 0; }
            break;
        case WM_DISPLAYCHANGE:
            self->ui.TryEnqueue([self] { self->Place(); });
            break;
        }
        return DefSubclassProc(h, msg, w, l);
    }

    // ---- explorer

    void Host::Hook()
    {
        std::thread([h = hwnd]
        {
            static std::mutex gate;
            std::lock_guard lock(gate);
            HMODULE dll = LoadLibraryW((ExeFolder() / L"StartifyHook.dll").c_str());
            if (!dll) { Log(L"no StartifyHook.dll"); return; }
            auto install = (decltype(&StartifyInstall))GetProcAddress(dll, "StartifyInstall");
            auto info = (decltype(&StartifyInfo))GetProcAddress(dll, "StartifyInfo");
            auto button = (decltype(&StartifyUseButton))GetProcAddress(dll, "StartifyUseButton");
            if (button) button(Config::Get().Flag(L"AnimateStartButton") && std::filesystem::exists(ExeFolder() / L"StartifyButton.dll"));
            if (auto bell = (decltype(&StartifyOldBell))GetProcAddress(dll, "StartifyOldBell")) bell(Config::Get().Flag(L"OldBell"));
            if (auto take = (decltype(&StartifyTakeStart))GetProcAddress(dll, "StartifyTakeStart")) take(Replacing());
            ControlPanel(!Replacing());
            if (!install || !info) { Log(L"odd StartifyHook.dll"); return; }
            int r = 0;
            // fresh explorer needs a moment
            for (int i = 0; i < 5 && (r = install(h)) != HOOK_OK; i++) Sleep(1000);
            HookInfo i{};
            info(&i);
            wchar_t text[200];
            swprintf_s(text, L"explorer hook %d, hr 0x%08x, %u tries, %s rva 0x%x", r, (unsigned)i.hr, i.attempts, i.where, i.rva);
            Log(text);
            // xaml diagnostics needs a second to go through the taskbar
            Sleep(2000);
            Log(FindWindowExW(HWND_MESSAGE, nullptr, L"StartifyButton", nullptr) ? L"start button ok" : L"no start button helper");
        }).detach();
    }

    void Host::WatchApps()
    {
        for (auto& dir : StartFolders())
            std::thread([this, dir]
            {
                HANDLE h = FindFirstChangeNotificationW(dir.c_str(), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME);
                while (h != INVALID_HANDLE_VALUE && WaitForSingleObject(h, INFINITE) == WAIT_OBJECT_0)
                {
                    // installers throw in a couple of shortcuts, wait for all of them
                    FindNextChangeNotification(h);
                    while (WaitForSingleObject(h, 1500) == WAIT_OBJECT_0) FindNextChangeNotification(h);
                    ui.TryEnqueue([this] { menu->ReloadApps(); });
                }
            }).detach();

        WatchSystemPins([this](auto added, auto removed) { ui.TryEnqueue([this, added, removed] { menu->SystemPins(added, removed); }); });

        try
        {
            static auto catalog = winrt::Windows::ApplicationModel::PackageCatalog::OpenForCurrentUser();
            auto poke = [this](auto&&, auto&& e) { if (e.IsComplete()) ui.TryEnqueue([this] { menu->ReloadApps(); }); };
            catalog.PackageInstalling(poke);
            catalog.PackageUninstalling(poke);
        }
        catch (...) { LogError(L"package catalog"); }
    }

    // typing in the menu ends up in windows search. search needs a moment to show up, so till then
    // everything typed waits here and goes in the right order, otherwise control becomes ontcrol
    static std::mutex typedLock;
    static std::wstring typed;
    static bool handing = false;
    static std::vector<KBDLLHOOKSTRUCT> heldBack;   // only the handoff thread touches it

    static LRESULT CALLBACK HoldKeys(int code, WPARAM w, LPARAM l)
    {
        auto& k = *(KBDLLHOOKSTRUCT*)l;
        if (code != HC_ACTION || (k.flags & LLKHF_INJECTED)) return CallNextHookEx(nullptr, code, w, l);
        // altgr brings a fake ctrl with it, windows makes a new one by itself
        if (!(k.vkCode == VK_LCONTROL && (k.scanCode & 0x200))) heldBack.push_back(k);
        return 1;
    }

    static void Pump(DWORD ms)
    {
        ULONGLONG end = GetTickCount64() + ms;
        for (ULONGLONG now; (now = GetTickCount64()) < end;)
        {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)(end - now), QS_ALLINPUT);
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        }
    }

    static INPUT KeyInput(WORD vk, WORD scan, DWORD flags)
    {
        INPUT i{ INPUT_KEYBOARD };
        i.ki.wVk = vk;
        i.ki.wScan = scan;
        i.ki.dwFlags = flags;
        return i;
    }

    static void SendAll(std::vector<INPUT>& all)
    {
        if (!all.empty()) SendInput((UINT)all.size(), all.data(), sizeof(INPUT));
        all.clear();
    }

    // win+s always opens on the main monitor, so move it over to where the menu was.
    // its frame gets hidden too, thats the outline around it
    struct Mover
    {
        HMONITOR to = nullptr;
        HWND window = nullptr;
        RECT home{};
        bool said = false;

        static bool Shown(HWND h)
        {
            DWORD cloaked = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            return IsWindowVisible(h) && !cloaked;
        }

        // same distance from the closer edge, or centered if it was
        static LONG Along(LONG a, LONG b, LONG from0, LONG from1, LONG to0, LONG to1)
        {
            LONG before = a - from0, after = from1 - b, size = b - a;
            if (std::abs(before - after) < 40) return (to0 + to1 - size) / 2;
            return before < after ? to0 + before : to1 - after - size;
        }

        void Move(HWND h)
        {
            RECT r{};
            MONITORINFO a{ sizeof(a) }, b{ sizeof(b) };
            HMONITOR from = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
            if (!GetWindowRect(h, &r) || IsRectEmpty(&r)) return;
            HRESULT border = S_FALSE;
            if (!said)
            {
                COLORREF none = DWMWA_COLOR_NONE;
                border = DwmSetWindowAttribute(h, DWMWA_BORDER_COLOR, &none, sizeof(none));
            }
            bool wrong = to && from != to && GetMonitorInfoW(from, &a) && GetMonitorInfoW(to, &b);
            BOOL ok = TRUE;
            DWORD error = 0;
            if (wrong)
            {
                if (!window) { window = h; home = r; }
                LONG x = Along(r.left, r.right, a.rcWork.left, a.rcWork.right, b.rcWork.left, b.rcWork.right);
                LONG y = Along(r.top, r.bottom, a.rcWork.top, a.rcWork.bottom, b.rcWork.top, b.rcWork.bottom);
                ok = SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                error = ok ? 0 : GetLastError();
            }
            if (!said)
                Log(L"search at " + std::to_wstring(r.left) + L"," + std::to_wstring(r.top) + L" " + std::to_wstring(r.right - r.left) + L"x" + std::to_wstring(r.bottom - r.top)
                    + L", wrong monitor " + std::to_wstring(wrong) + L", move " + std::to_wstring(ok) + L" err " + std::to_wstring(error) + L", border " + std::to_wstring(border));
            said = true;
        }

        // back where windows left it once its closed, so it doesnt get confused next time
        void GoHome()
        {
            if (!window) return;
            while (IsWindow(window) && Shown(window)) Sleep(100);
            std::lock_guard lock(typedLock);
            if (!handing && IsWindow(window)) SetWindowPos(window, nullptr, home.left, home.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    };

    static void HandOver(HANDLE hooked, Mover& mover)
    {
        heldBack.clear();
        HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, HoldKeys, GetModuleHandleW(nullptr), 0);
        if (!hook) Log(L"cant hold the keys back");
        SetEvent(hooked);

        // win+shift+s is the snipping tool, so let go of shift and altgr for a moment
        std::vector<WORD> mods;
        for (WORD vk : { VK_LSHIFT, VK_RSHIFT, VK_RMENU }) if (GetAsyncKeyState(vk) & 0x8000) mods.push_back(vk);
        auto extended = [](WORD vk) -> DWORD { return vk == VK_RMENU || vk == VK_RSHIFT ? KEYEVENTF_EXTENDEDKEY : 0; };
        std::vector<INPUT> all;
        for (WORD vk : mods) all.push_back(KeyInput(vk, 0, extended(vk) | KEYEVENTF_KEYUP));
        all.push_back(KeyInput('S', 0, KEYEVENTF_KEYUP));
        SendAll(all);
        Tap({ VK_LWIN, 'S' });

        bool there = false;
        for (int ms = 0; ms < 2000 && !there; ms += 15)
        {
            Pump(15);
            HWND s = SearchWindow();
            if (s) mover.Move(s);
            there = s && GetForegroundWindow() == s;
        }
        // its box takes the focus a bit after the window
        if (there)
            for (int i = 0; i < 10; i++)
            {
                Pump(15);
                if (HWND s = SearchWindow()) mover.Move(s);
            }
        else Log(L"search didnt show up");

        for (bool first = true;; first = false)
        {
            std::wstring text;
            {
                std::lock_guard lock(typedLock);
                text.swap(typed);
                if (!there || (!first && text.empty() && heldBack.empty()))
                {
                    if (hook) UnhookWindowsHookEx(hook);
                    handing = false;
                    return;
                }
            }
            for (wchar_t c : text)
                for (DWORD up : { 0ul, (DWORD)KEYEVENTF_KEYUP }) all.push_back(KeyInput(0, c, KEYEVENTF_UNICODE | up));
            if (first) for (WORD vk : mods) all.push_back(KeyInput(vk, 0, extended(vk)));
            for (auto& k : heldBack)
                all.push_back(KeyInput((WORD)k.vkCode, (WORD)k.scanCode, (k.flags & LLKHF_EXTENDED ? KEYEVENTF_EXTENDEDKEY : 0) | (k.flags & LLKHF_UP ? KEYEVENTF_KEYUP : 0)));
            heldBack.clear();
            SendAll(all);
            Pump(20);
        }
    }

    void Host::Search(wchar_t c)
    {
        {
            std::lock_guard lock(typedLock);
            typed += c;
            if (handing) return;
            handing = true;
        }
        winrt::handle hooked{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
        HANDLE copy = nullptr;
        DuplicateHandle(GetCurrentProcess(), hooked.get(), GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
        std::thread([copy, where = monitor]
        {
            Mover mover{ where };
            HandOver(copy, mover);
            CloseHandle(copy);
            mover.GoHome();
        }).detach();
        // hide only when the keys are held, otherwise the next letter lands in the window under us
        WaitForSingleObject(hooked.get(), 200);
        Close(true);
    }

    // ---- the rest

    void Host::SettingsChanged()
    {
        if (!menu) return;
        menu->ApplySettings();
        Place();
        Flyouts::Get().Apply();
        bool replace = Replacing();
        if (!replace) Close(true);
        ControlPanel(!replace);
        if (HMODULE dll = GetModuleHandleW(L"StartifyHook.dll"))
        {
            if (auto bell = (decltype(&StartifyOldBell))GetProcAddress(dll, "StartifyOldBell")) bell(Config::Get().Flag(L"OldBell"));
            if (auto take = (decltype(&StartifyTakeStart))GetProcAddress(dll, "StartifyTakeStart")) take(replace);
        }
    }

    std::vector<AppPtr> Host::Apps() { return menu ? menu->Apps() : std::vector<AppPtr>{}; }

    bool Host::AddGif(std::wstring const& file)
    {
        if (!menu || !menu->AddGif(file)) return false;
        // show it off
        if (state == State::Hidden && Replacing()) Open(MonitorFromWindow(g_settings, MONITOR_DEFAULTTONEAREST));
        return true;
    }

    void Host::OpenSettings()
    {
        if (!settings)
        {
            settings = mux::Window();
            settings.Title(Tr(L"Startify settings"));
            settings.SystemBackdrop(muxm::MicaBackdrop());
            settings.Content(winrt::make<winrt::Startify::implementation::SettingsPage>());
            settings.Closed([this](auto&&, auto&&) { settings = nullptr; g_settings = nullptr; });
            HWND h = g_settings = HandleOf(settings);
            // windows leaves the title bar white in dark mode
            auto page = settings.Content().as<mux::FrameworkElement>();
            auto header = [h](mux::FrameworkElement const& e)
            {
                BOOL dark = e.ActualTheme() == mux::ElementTheme::Dark;
                COLORREF back = dark ? RGB(0x20, 0x20, 0x20) : DWMWA_COLOR_DEFAULT;
                DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
                DwmSetWindowAttribute(h, DWMWA_CAPTION_COLOR, &back, sizeof(back));
            };
            page.Loaded([header](auto&& e, auto&&) { header(e.template as<mux::FrameworkElement>()); });
            page.ActualThemeChanged([header](mux::FrameworkElement const& e, auto&&) { header(e); });
            header(page);
            double s = GetDpiForWindow(h) / 96.0;
            settings.AppWindow().Resize({ (int)(760 * s), (int)(820 * s) });
            HICON icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
            SendMessageW(h, WM_SETICON, ICON_BIG, (LPARAM)icon);
            SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)icon);
        }
        settings.Activate();
        SetForegroundWindow(HandleOf(settings));
    }

    void Host::Exit()
    {
        // give the stock menu back
        if (HMODULE dll = GetModuleHandleW(L"StartifyHook.dll"))
            if (auto remove = (decltype(&StartifyRemove))GetProcAddress(dll, "StartifyRemove")) remove();
        Flyouts::Get().Stop();
        Log(L"bye");
        // sometimes something in there doesnt want to end, and then a new build cant replace the exe
        std::thread([]
        {
            Sleep(1500);
            TerminateProcess(GetCurrentProcess(), 0);
        }).detach();
        mux::Application::Current().Exit();
    }
}
