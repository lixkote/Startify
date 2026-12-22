// makes the taskbar start button behave like the real menu opened: active look and the logo bounce.
// sits in explorer. uses xaml diagnostics, same documented door live visual tree in vs goes through
#include <windows.h>
#include <ocidl.h>
#include <xamlom.h>
#undef GetCurrentTime
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <atomic>
#include <mutex>
#include <vector>

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
namespace wuc = winrt::Windows::UI::Composition;

static const CLSID CLSID_Tap = { 0x6e0f7a3c, 0x91d2, 0x4b58, { 0xa7, 0x14, 0x3c, 0x5e, 0x88, 0x0d, 0xb2, 0x41 } };
static HINSTANCE g_self;
static std::mutex g_gate;
static std::vector<weak_ref<Controls::Control>> g_buttons;
static std::atomic<bool> g_open;

static FrameworkElement FindIcon(DependencyObject const& root)
{
    int n = Media::VisualTreeHelper::GetChildrenCount(root);
    for (int i = 0; i < n; i++)
    {
        auto c = Media::VisualTreeHelper::GetChild(root, i);
        auto e = c.try_as<FrameworkElement>();
        if (e && e.Name() == L"Icon") return e;
        if (auto deep = FindIcon(c)) return deep;
    }
    return nullptr;
}

// quick squeeze and a springy way back
static void BounceLogo(Controls::Control const& button, bool open)
{
    auto icon = FindIcon(button);
    if (!icon) return;
    auto v = Hosting::ElementCompositionPreview::GetElementVisual(icon);
    auto c = v.Compositor();
    v.CenterPoint({ (float)icon.ActualWidth() / 2, (float)icon.ActualHeight() / 2, 0 });
    auto a = c.CreateVector3KeyFrameAnimation();
    float low = open ? 0.76f : 0.88f, high = open ? 1.1f : 1.04f;
    a.InsertKeyFrame(0.28f, { low, low, 1 }, c.CreateCubicBezierEasingFunction({ 0.3f, 0 }, { 0.2f, 1 }));
    a.InsertKeyFrame(0.62f, { high, high, 1 }, c.CreateCubicBezierEasingFunction({ 0.3f, 0 }, { 0.2f, 1 }));
    a.InsertKeyFrame(1, { 1, 1, 1 }, c.CreateCubicBezierEasingFunction({ 0.4f, 0 }, { 0.3f, 1 }));
    a.Duration(std::chrono::milliseconds(open ? 380 : 260));
    v.StartAnimation(L"Scale", a);
}

static void Show(Controls::Control const& button, bool open)
{
    VisualStateManager::GoToState(button, open ? L"ActiveNormal" : L"InactiveNormal", true);
}

static void Apply(bool open, HMONITOR where)
{
    g_open = open;
    std::vector<weak_ref<Controls::Control>> all;
    {
        std::lock_guard lock(g_gate);
        all = g_buttons;
    }
    for (auto& w : all)
    {
        auto b = w.get();
        if (!b) continue;
        try
        {
            b.Dispatcher().RunAsync(Windows::UI::Core::CoreDispatcherPriority::High, [w, open]
            {
                try
                {
                    auto b = w.get();
                    if (!b) return;
                    Show(b, open);
                    BounceLogo(b, open);
                }
                catch (...) {}
            });
        }
        catch (...) {}
    }
    (void)where;
}

static void Found(Controls::Control const& button)
{
    if (Automation::AutomationProperties::GetAutomationId(button) != L"StartButton") return;
    // hovering makes the button forget its active
    button.PointerExited([](auto&& s, auto&&)
    {
        if (!g_open) return;
        auto b = s.template try_as<Controls::Control>();
        if (!b) return;
        b.Dispatcher().RunAsync(Windows::UI::Core::CoreDispatcherPriority::Low, [w = make_weak(b)]
        {
            try { if (auto b = w.get(); b && g_open) Show(b, true); }
            catch (...) {}
        });
    });
    std::lock_guard lock(g_gate);
    std::erase_if(g_buttons, [](auto& w) { return !w.get(); });
    g_buttons.push_back(make_weak(button));
}

struct Tap : implements<Tap, IObjectWithSite, IVisualTreeServiceCallback2, non_agile>
{
    com_ptr<IXamlDiagnostics> diag;
    com_ptr<IVisualTreeService> tree;

    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override
    {
        if (!site) return S_OK;
        site->QueryInterface(IID_PPV_ARGS(diag.put()));
        site->QueryInterface(IID_PPV_ARGS(tree.put()));
        if (!diag || !tree) return E_NOINTERFACE;
        // from this thread it would wait for itself
        AddRef();
        HANDLE t = CreateThread(nullptr, 0, [](void* p) -> DWORD
        {
            auto me = (Tap*)p;
            me->tree->AdviseVisualTreeChange(static_cast<IVisualTreeServiceCallback2*>(me));
            me->Release();
            return 0;
        }, this, 0, nullptr);
        if (t) CloseHandle(t);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID, void** out) noexcept override
    {
        *out = nullptr;
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement e, VisualMutationType type) noexcept override
    {
        try
        {
            if (type != Add || !e.Type || wcscmp(e.Type, L"Taskbar.ExperienceToggleButton")) return S_OK;
            Windows::Foundation::IInspectable o{ nullptr };
            if (FAILED(diag->GetIInspectableFromHandle(e.Handle, reinterpret_cast<::IInspectable**>(put_abi(o)))) || !o) return S_OK;
            if (auto b = o.try_as<Controls::Control>()) Found(b);
        }
        catch (...) {}
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept override { return S_OK; }
};

struct Factory : implements<Factory, IClassFactory, non_agile>
{
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override
    {
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        try { return make_self<Tap>()->QueryInterface(iid, out); }
        catch (...) { return to_hresult(); }
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override { return S_OK; }
};

#pragma comment(linker, "/export:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/export:DllCanUnloadNow,PRIVATE")

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** out)
{
    *out = nullptr;
    if (clsid != CLSID_Tap) return CLASS_E_CLASSNOTAVAILABLE;
    try { return make_self<Factory>()->QueryInterface(iid, out); }
    catch (...) { return to_hresult(); }
}

STDAPI DllCanUnloadNow() { return S_FALSE; }

static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_APP) { Apply(w != 0, (HMONITOR)l); return 0; }
    return DefWindowProcW(h, msg, w, l);
}

static DWORD WINAPI Worker(void*)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = g_self;
    wc.lpszClassName = L"StartifyButton";
    RegisterClassW(&wc);
    if (!CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_self, nullptr)) return 0;

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE xaml = GetModuleHandleW(L"Windows.UI.Xaml.dll");
    auto init = xaml ? (decltype(&InitializeXamlDiagnosticsEx))GetProcAddress(xaml, "InitializeXamlDiagnosticsEx") : nullptr;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(g_self, self, MAX_PATH);
    // every number can be taken once, other tools use them too
    for (int i = 1; init && i < 1000; i++)
    {
        wchar_t name[40];
        wsprintfW(name, L"VisualDiagConnection%d", i);
        if (init(name, GetCurrentProcessId(), L"", self, CLSID_Tap, nullptr) != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}

extern "C" __declspec(dllexport) void WINAPI StartifyButtonStart()
{
    static std::atomic<bool> once;
    if (once.exchange(true)) return;
    HMODULE pinned;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&g_self, &pinned);
    if (HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr)) CloseHandle(t);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_self = self;
        DisableThreadLibraryCalls(self);
    }
    return TRUE;
}
