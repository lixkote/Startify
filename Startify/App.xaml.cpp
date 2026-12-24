#include "pch.h"
#include "App.xaml.h"
#include "Core.h"
#include "Apps.h"
#include "Host.h"

using namespace winrt;

static bool HasArg(const wchar_t* what)
{
    int n = 0;
    PWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    bool found = false;
    for (int i = 1; i < n; i++) found |= !_wcsicmp(a[i], what);
    LocalFree(a);
    return found;
}

static const wchar_t* ToggleSignal = L"Local\\Startify.Next.Toggle";
static const wchar_t* ExitSignal = L"Local\\Startify.Next.Exit";
static const wchar_t* SettingsSignal = L"Local\\Startify.Next.Settings";

static bool Signal(const wchar_t* name)
{
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (!e) return false;
    SetEvent(e);
    CloseHandle(e);
    return true;
}

static bool Alive(const wchar_t* mutex)
{
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, mutex);
    if (m) CloseHandle(m);
    return m != nullptr;
}

static void Listen(const wchar_t* name, std::function<void()> action)
{
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, name);
    std::thread([e, action, ui = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread()]
    {
        while (WaitForSingleObject(e, INFINITE) == WAIT_OBJECT_0) ui.TryEnqueue([action] { action(); });
    }).detach();
}

namespace winrt::Startify::implementation
{
    App::App()
    {
        UnhandledException([](auto&&, Microsoft::UI::Xaml::UnhandledExceptionEventArgs const& e)
        {
            // a broken tile or shortcut shouldnt take the whole start menu down
            wchar_t hr[24];
            swprintf_s(hr, L" 0x%08x", (unsigned)e.Exception().value);
            st::Log(L"unhandled: " + std::wstring(e.Message()) + hr);
            e.Handled(true);
        });
    }

    void App::OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&)
    {
        auto& host = st::Host::Get();
        try
        {
            if (HasArg(L"--settings")) { host.OpenSettings(); return; }
            Listen(ToggleSignal, [&host] { host.Toggle(); });
            Listen(ExitSignal, [&host] { host.Exit(); });
            Listen(SettingsSignal, [&host] { host.OpenSettings(); });
            host.Start(!HasArg(L"--background"));
        }
        catch (...)
        {
            st::LogError(L"start");
            ExitProcess(1);
        }
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    // everything we start gets our folder, explorer has system32 there
    wchar_t sys[MAX_PATH]{};
    if (GetSystemDirectoryW(sys, MAX_PATH)) SetCurrentDirectoryW(sys);

    if (HasArg(L"--exit"))
    {
        Signal(ExitSignal);
        for (int i = 0; i < 40 && Alive(L"Local\\Startify.Next"); i++) Sleep(100);
        return 0;
    }
    if (Alive(L"Local\\Startify.Next"))
    {
        // foreground rights go to the one thats already running
        AllowSetForegroundWindow(ASFW_ANY);
        Signal(HasArg(L"--settings") ? SettingsSignal : ToggleSignal);
        return 0;
    }
    if (!HasArg(L"--settings"))
    {
        CreateMutexW(nullptr, FALSE, L"Local\\Startify.Next");
        // 0.3 cant sit on the same button, ask it to leave
        if (Signal(L"Local\\Startify.Exit"))
        {
            st::Log(L"asked old startify to quit");
            for (int i = 0; i < 40 && Alive(L"Local\\Startify.Instance"); i++) Sleep(100);
        }
        st::FindAppsEarly();
    }

    init_apartment(apartment_type::single_threaded);
    Microsoft::UI::Xaml::Application::Start([](auto&&) { make<Startify::implementation::App>(); });
    return 0;
}
