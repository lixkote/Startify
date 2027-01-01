// swaps the w11 start menu for startify at the source.
// win key, ctrl+esc, the start button and touch all end up in XamlLauncher::ShowStartView
// (twinui.pcshell.dll, in explorer). we sit on that one function, so the stock menu never even starts to open.
// the dll is loaded in startify (Install/Remove) and in explorer (everything else)
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <servprov.h>
#include "StartifyHook.h"
#include "minhook/include/MinHook.h"

#define EVENT_NAME L"Local\\Startify.HookRemove"
#define BELL_EVENT L"Local\\Startify.Bell"

#ifdef _MSC_VER
#pragma section(".shared", read, write, shared)
#define SHARED __declspec(allocate(".shared"))
#else
#define SHARED __attribute__((section(".shared"), shared))
#endif

SHARED HWND s_host = NULL;
SHARED DWORD s_hostPid = 0;
SHARED HookInfo s_info = { 0 };
SHARED LONG s_button = 0;
SHARED LONG s_bell = 0;
SHARED LONG s_start = 1;

static const GUID CLSID_ImmersiveShell_ = { 0xc2f03a33, 0x21f5, 0x47fa, { 0xb4, 0xbb, 0x15, 0x63, 0x62, 0xa2, 0xf2, 0x39 } };
static const GUID SID_ImmersiveLauncher_ = { 0x6f86e01c, 0xc649, 0x4d61, { 0xbe, 0x23, 0xf1, 0x32, 0x2d, 0xde, 0xca, 0x9d } };
static const GUID IID_ImmersiveLauncher_ = { 0xd8d60399, 0xa0f1, 0xf987, { 0x55, 0x51, 0x32, 0x1f, 0xd1, 0xb4, 0x98, 0x64 } };
static const GUID IID_ServiceProvider_ = { 0x6d5140c1, 0x7436, 0x11ce, { 0x80, 0x34, 0x00, 0xaa, 0x00, 0x60, 0x09, 0xfa } };

typedef HRESULT (WINAPI *ShowStartView_t)(void *self, int method, int flags);

static HINSTANCE g_self;
static UINT g_probeMsg, g_toggleMsg;

// ---- explorer side

static ShowStartView_t g_original;
static void *g_target;
static HANDLE g_stop, g_hostProcess, g_bellAsked;
static DWORD g_hostPid;
static volatile LONG g_inside, g_installed;

// windows also calls this by itself: 4 background, 6 app closed, 14 unlock. tablet leftovers, nobody pressed anything
static BOOL Uninvited(int method) { return method == 4 || method == 6 || method == 14; }

static BOOL AskStartify(int method, int flags)
{
    HWND host = s_host;
    DWORD pid = 0;
    if (!s_start) return FALSE;
    // startify gone or stuck -> stock menu, never leave the user without any start
    if (!host || !GetWindowThreadProcessId(host, &pid) || pid != s_hostPid || IsHungAppWindow(host)) return FALSE;
    // explorer has the right to the foreground here, pass it on
    if (Uninvited(method)) return TRUE;
    AllowSetForegroundWindow(pid);
    return PostMessageW(host, g_toggleMsg, (WPARAM)method, (LPARAM)flags);
}

static HRESULT WINAPI ShowStartViewHook(void *self, int method, int flags)
{
    HRESULT hr = S_OK;
    InterlockedIncrement(&g_inside);
    InterlockedIncrement(&s_info.hits);
    s_info.lastMethod = method;
    s_info.lastFlags = flags;
    if (!AskStartify(method, flags)) hr = g_original(self, method, flags);
    InterlockedDecrement(&g_inside);
    return hr;
}

// ---- the notification icon. startallback draws it with drawtext, one letter of segoe fluent icons.
// the w10 speech bubbles are still in that font, so its enough to swap the letter

static int (WINAPI *g_drawText)(HDC, LPCWSTR, int, LPRECT, UINT);

static int WINAPI DrawTextHook(HDC dc, LPCWSTR text, int count, LPRECT r, UINT format)
{
    // nothing new, the same with do not disturb on, something new, and that with do not disturb. filled only when theres something
    static const WCHAR bells[] = { 0xF2A3, 0xF285, 0xF2A5, 0xF2A8 }, bubbles[] = { 0xE91C, 0xEE79, 0xE7E7, 0xEE7A };
    WCHAR bubble[2] = { 0 }, face[LF_FACESIZE];
    WORD glyph;
    int i, result;
    InterlockedIncrement(&g_inside);
    if (s_bell && text && (count == 1 || (count == -1 && text[0] && !text[1])))
        for (i = 0; i < 4; i++)
            if (text[0] == bells[i] && GetTextFaceW(dc, LF_FACESIZE, face) && !lstrcmpiW(face, L"Segoe Fluent Icons"))
            {
                bubble[0] = bubbles[i];
                if (GetGlyphIndicesW(dc, bubble, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) == 1 && glyph != 0xFFFF) { text = bubble; count = 1; }
                break;
            }
    result = g_drawText(dc, text, count, r, format);
    InterlockedDecrement(&g_inside);
    return result;
}

// ---- tray flyouts sliding away. explorer cloaks the window right when it closes, so it waits here until its out of the screen.
// StartifyFlyouts.dll answers when theres something to wait for

typedef struct { DWORD what; void *data; SIZE_T size; } Composition;
static BOOL (WINAPI *g_composition)(HWND, Composition *);
static struct { HWND window; UINT_PTR timer; DWORD value; } g_leaving[4];

static VOID CALLBACK CloakLater(HWND unused, UINT msg, UINT_PTR id, DWORD now)
{
    int i;
    (void)unused; (void)msg; (void)now;
    KillTimer(NULL, id);
    for (i = 0; i < 4; i++)
        if (g_leaving[i].window && g_leaving[i].timer == id)
        {
            Composition c = { 17, &g_leaving[i].value, sizeof(DWORD) };
            if (IsWindow(g_leaving[i].window)) g_composition(g_leaving[i].window, &c);
            g_leaving[i].window = NULL;
            InterlockedDecrement(&g_inside);
        }
}

static BOOL IsShellHost(HWND h)
{
    WCHAR path[MAX_PATH], *name;
    DWORD pid = 0, size = MAX_PATH;
    HANDLE p;
    BOOL ok;
    if (!GetClassNameW(h, path, MAX_PATH) || lstrcmpW(path, L"Windows.UI.Core.CoreWindow")) return FALSE;
    GetWindowThreadProcessId(h, &pid);
    p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return FALSE;
    ok = QueryFullProcessImageNameW(p, 0, path, &size);
    CloseHandle(p);
    name = ok ? wcsrchr(path, L'\\') : NULL;
    return name && !lstrcmpiW(name + 1, L"ShellExperienceHost.exe");
}

static BOOL WINAPI CompositionHook(HWND h, Composition *c)
{
    BOOL result;
    int i;
    InterlockedIncrement(&g_inside);
    // 17 is the cloak
    if (c && c->what == 17 && c->data && c->size >= sizeof(DWORD) && IsShellHost(h))
    {
        DWORD value = *(DWORD *)c->data;
        DWORD_PTR answer = 0;
        for (i = 0; i < 4; i++)
            if (g_leaving[i].window == h)
            {
                // changed its mind, or says it twice
                if (value) { InterlockedDecrement(&g_inside); return TRUE; }
                KillTimer(NULL, g_leaving[i].timer);
                g_leaving[i].window = NULL;
                InterlockedDecrement(&g_inside);
            }
        if (value && SendMessageTimeoutW(h, SLIDE_ASK, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &answer) && answer == SLIDE_YES)
            for (i = 0; i < 4; i++)
                if (!g_leaving[i].window && (g_leaving[i].timer = SetTimer(NULL, 0, SLIDE_MS, CloakLater)) != 0)
                {
                    // stays counted until the timer
                    g_leaving[i].window = h;
                    g_leaving[i].value = value;
                    return TRUE;
                }
    }
    result = g_composition(h, c);
    InterlockedDecrement(&g_inside);
    return result;
}

// the w10 animation comes separately. with animations off for that window dwm just makes it disappear, before ours even moves
static BOOL (WINAPI *g_transition)(HWND, DWORD, void *, void *, void *, void *, void *);

static BOOL WINAPI TransitionHook(HWND h, DWORD target, void *a, void *b, void *c, void *d, void *e)
{
    BOOL result = TRUE;
    DWORD_PTR answer = 0;
    InterlockedIncrement(&g_inside);
    if (!IsShellHost(h) || !SendMessageTimeoutW(h, SLIDE_HAS, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 60, &answer) || answer != SLIDE_YES)
        result = g_transition(h, target, a, b, c, d, e);
    InterlockedDecrement(&g_inside);
    return result;
}

static void Slides(void)
{
    HMODULE user = GetModuleHandleW(L"user32.dll");
    void *f = (void *)GetProcAddress(user, "SetWindowCompositionAttribute"), *t = (void *)GetProcAddress(user, "SetWindowCompositionTransition");
    if (f && MH_CreateHook(f, (void *)CompositionHook, (void **)&g_composition) == MH_OK) MH_EnableHook(f);
    if (t && MH_CreateHook(t, (void *)TransitionHook, (void **)&g_transition) == MH_OK) MH_EnableHook(t);
}

static BOOL CALLBACK RedrawBar(HWND h, LPARAM unused)
{
    WCHAR name[40];
    (void)unused;
    if (GetClassNameW(h, name, 40) && (!lstrcmpW(name, L"Shell_TrayWnd") || !lstrcmpW(name, L"Shell_SecondaryTrayWnd")))
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    return TRUE;
}

static void Bell(void)
{
    // only startallback has that bell
    void *draw = (void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "DrawTextW");
    if (!draw || (!g_drawText && (!s_bell || !GetModuleHandleW(L"StartAllBackX64.dll")))) return;
    if (!g_drawText && MH_CreateHook(draw, (void *)DrawTextHook, (void **)&g_drawText) != MH_OK) { g_drawText = NULL; return; }
    if (s_bell) MH_EnableHook(draw);
    else MH_DisableHook(draw);
    EnumWindows(RedrawBar, 0);
}

// takes everything back when startify exits, crashes or gets killed
static DWORD WINAPI Janitor(void *unused)
{
    HANDLE wait[3] = { g_hostProcess, g_stop, g_bellAsked };
    int i;
    (void)unused;
    Slides();
    Bell();
    while (WaitForMultipleObjects(g_bellAsked ? 3 : 2, wait, FALSE, INFINITE) == WAIT_OBJECT_0 + 2) Bell();
    MH_DisableHook(MH_ALL_HOOKS);
    if (g_drawText) EnumWindows(RedrawBar, 0);
    // someone may still be on the way out of our code
    for (i = 0; i < 100 && g_inside; i++) Sleep(100);
    Sleep(300);
    // stuck for 10s, leave the dll in, a leak beats a crash
    if (g_inside) return 0;
    MH_Uninitialize();
    CloseHandle(g_hostProcess);
    CloseHandle(g_stop);
    if (g_bellAsked) CloseHandle(g_bellAsked);
    InterlockedExchange(&g_installed, 0);
    FreeLibraryAndExitThread(g_self, 0);
    return 0;
}

static HMODULE ModuleOf(const void *p)
{
    HMODULE m = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)p, &m);
    return m;
}

static BOOL IsCode(const void *p)
{
    MEMORY_BASIC_INFORMATION mbi;
    const DWORD x = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return VirtualQuery(p, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT && (mbi.Protect & x);
}

// vtable may point at a "sub rcx,n / jmp real" thunk, code inside the dll calls the real one directly
static BYTE *SkipThunks(BYTE *p)
{
    int i;
    for (i = 0; i < 4; i++)
    {
        BYTE *q = p;
        if (q[0] == 0x48 && q[1] == 0x83 && q[2] == 0xE9) q += 4;
        else if (q[0] == 0x48 && q[1] == 0x81 && q[2] == 0xE9) q += 7;
        if (q[0] == 0xE9) p = q + 5 + *(INT32 *)(q + 1);
        else if (q[0] == 0xEB) p = q + 2 + (signed char)q[1];
        else return p;
    }
    return p;
}

// separate dll cause xaml diagnostics never lets go of it, this one here has to stay unloadable
static void LoadButton(void)
{
    WCHAR path[MAX_PATH], *slash;
    HMODULE button;
    void (WINAPI *start)(void);
    if (!s_button || !GetModuleFileNameW(g_self, path, MAX_PATH)) return;
    slash = wcsrchr(path, L'\\');
    if (!slash || slash - path > MAX_PATH - 24) return;
    lstrcpyW(slash + 1, L"StartifyButton.dll");
    button = LoadLibraryW(path);
    start = button ? (void (WINAPI *)(void))GetProcAddress(button, "StartifyButtonStart") : NULL;
    if (start) start();
}

static int Patch(void **vtable)
{
    WCHAR path[MAX_PATH] = L"", *name;
    HMODULE launcher = ModuleOf(vtable), extra;
    HANDLE thread;
    BYTE *target;

    if (launcher) GetModuleFileNameW(launcher, path, MAX_PATH);
    name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    lstrcpynW(s_info.where, name, 64);
    // combase, actxprxy and such = proxy
    if (lstrcmpiW(name, L"twinui.pcshell.dll")) return HOOK_PROXY;

    target = (BYTE *)vtable[3];
    if (ModuleOf(target) != launcher || !IsCode(target)) return HOOK_ODD_CODE;
    target = SkipThunks(target);
    if (ModuleOf(target) != launcher || !IsCode(target)) return HOOK_ODD_CODE;
    s_info.rva = (DWORD)(target - (BYTE *)launcher);

    g_hostProcess = OpenProcess(SYNCHRONIZE, FALSE, s_hostPid);
    g_stop = CreateEventW(NULL, TRUE, FALSE, EVENT_NAME);
    if (!g_hostProcess || !g_stop) return HOOK_PATCH;
    ResetEvent(g_stop);
    g_bellAsked = CreateEventW(NULL, FALSE, FALSE, BELL_EVENT);

    g_hostPid = s_hostPid;
    g_target = target;
    if (MH_Initialize() != MH_OK) return HOOK_PATCH;
    if (MH_CreateHook(target, (void *)ShowStartViewHook, (void **)&g_original) != MH_OK || MH_EnableHook(target) != MH_OK)
    {
        MH_Uninitialize();
        return HOOK_PATCH;
    }

    // own reference, windows drops its one as soon as startify unhooks
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&g_self, &extra);
    thread = CreateThread(NULL, 0, Janitor, NULL, 0, NULL);
    if (thread) CloseHandle(thread);
    LoadButton();
    return HOOK_OK;
}

static int Probe(void)
{
    IServiceProvider *shell = NULL;
    IUnknown *launcher = NULL;
    int state = HOOK_NO_COM;

    if (InterlockedCompareExchange(&g_installed, 1, 0))
    {
        // same startify asking again is fine
        return g_hostPid == s_hostPid && WaitForSingleObject(g_hostProcess, 0) == WAIT_TIMEOUT
            && WaitForSingleObject(g_stop, 0) == WAIT_TIMEOUT ? HOOK_OK : HOOK_BUSY;
    }
    s_info.where[0] = 0;
    s_info.hr = CoCreateInstance(&CLSID_ImmersiveShell_, NULL, CLSCTX_LOCAL_SERVER, &IID_ServiceProvider_, (void **)&shell);
    if (SUCCEEDED(s_info.hr))
    {
        s_info.hr = IServiceProvider_QueryService(shell, &SID_ImmersiveLauncher_, &IID_ImmersiveLauncher_, (void **)&launcher);
        if (SUCCEEDED(s_info.hr) && launcher)
        {
            state = Patch(*(void ***)launcher);
            IUnknown_Release(launcher);
        }
        IServiceProvider_Release(shell);
    }
    if (state != HOOK_OK) InterlockedExchange(&g_installed, 0);
    return state;
}

static DWORD WINAPI ProbeMta(void *unused)
{
    int state;
    (void)unused;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    state = Probe();
    CoUninitialize();
    InterlockedExchange(&s_info.state, state);
    FreeLibraryAndExitThread(g_self, 0);
    return 0;
}

static LRESULT CALLBACK GetMsgProc(int code, WPARAM wParam, LPARAM lParam)
{
    MSG *msg = (MSG *)lParam;
    if (code == HC_ACTION && wParam == PM_REMOVE && msg->message == g_probeMsg)
    {
        BOOL mta = msg->wParam != 0;
        msg->message = WM_NULL;
        s_info.thread = GetCurrentThreadId();
        if (mta)
        {
            HMODULE extra;
            HANDLE t;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&g_self, &extra);
            t = CreateThread(NULL, 0, ProbeMta, NULL, 0, NULL);
            if (t) CloseHandle(t);
        }
        else InterlockedExchange(&s_info.state, Probe());
    }
    return CallNextHookEx(NULL, code, wParam, lParam);
}

// ---- startify side

#define MAX_THREADS 64

typedef struct
{
    DWORD pid;
    int count;
    HWND windows[MAX_THREADS];
    DWORD threads[MAX_THREADS];
} ThreadList;

static BOOL CALLBACK AddWindow(HWND h, LPARAM p)
{
    ThreadList *list = (ThreadList *)p;
    DWORD pid = 0, tid = GetWindowThreadProcessId(h, &pid);
    int i;
    if (!h || pid != list->pid || list->count == MAX_THREADS) return TRUE;
    for (i = 0; i < list->count; i++) if (list->threads[i] == tid) return TRUE;
    list->threads[list->count] = tid;
    list->windows[list->count++] = h;
    return TRUE;
}

static int Ask(HWND window, DWORD thread, BOOL mta, int ms)
{
    HHOOK hook = SetWindowsHookExW(WH_GETMESSAGE, GetMsgProc, g_self, thread);
    int i;
    if (!hook) return HOOK_NO_COM;
    s_info.attempts++;
    InterlockedExchange(&s_info.state, HOOK_PENDING);
    PostMessageW(window, g_probeMsg, mta, 0);
    for (i = 0; i < ms / 10 && s_info.state == HOOK_PENDING; i++) Sleep(10);
    UnhookWindowsHookEx(hook);
    return s_info.state == HOOK_PENDING ? HOOK_TIMEOUT : s_info.state;
}

static BOOL ArmExplorer(DWORD pid)
{
    USHORT process = 0, machine = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    BOOL arm = FALSE;
    if (h)
    {
        arm = IsWow64Process2(h, &process, &machine) && machine == IMAGE_FILE_MACHINE_ARM64;
        CloseHandle(h);
    }
    return arm;
}

int WINAPI StartifyInstall(HWND host)
{
    ThreadList list = { 0 };
    HWND tray = FindWindowW(L"Shell_TrayWnd", NULL), h;
    int i, round, state = HOOK_NO_SHELL, best = HOOK_NO_COM;

    ZeroMemory(&s_info, sizeof(s_info));
    s_info.state = state;
    if (!tray) return state;
    GetWindowThreadProcessId(tray, &list.pid);
#if defined(_M_X64) || defined(__x86_64__)
    if (ArmExplorer(list.pid)) return s_info.state = HOOK_ARCH;
#endif
    s_host = host;
    s_hostPid = GetCurrentProcessId();

    // the launcher has to be asked for on its own thread, anywhere else com hands out a proxy.
    // its most likely the immersive shell one, if not go through all of them
    AddWindow(FindWindowW(L"ApplicationManager_ImmersiveShellWindow", NULL), (LPARAM)&list);
    AddWindow(tray, (LPARAM)&list);
    AddWindow(GetShellWindow(), (LPARAM)&list);
    EnumWindows(AddWindow, (LPARAM)&list);
    for (h = NULL; (h = FindWindowExW(HWND_MESSAGE, h, NULL, NULL)) != NULL;) AddWindow(h, (LPARAM)&list);

    for (round = 0; round < 6; round++)
    {
        for (i = 0; i < list.count; i++)
        {
            state = Ask(list.windows[i], list.threads[i], FALSE, i < 3 ? 1500 : 300);
            if (state == HOOK_OK || state == HOOK_ODD_CODE || state == HOOK_PATCH) goto done;
            if (state == HOOK_BUSY) break;
            if (state == HOOK_PROXY) best = state;
        }
        if (state != HOOK_BUSY)
        {
            state = Ask(tray, GetWindowThreadProcessId(tray, NULL), TRUE, 1500);
            if (state != HOOK_OK && state != HOOK_BUSY && best == HOOK_PROXY) state = best;
            if (state != HOOK_BUSY) break;
        }
        // old startify just died, explorer needs a moment to clean up
        Sleep(500);
    }
done:
    InterlockedExchange(&s_info.state, state);
    return state;
}

void WINAPI StartifyRemove(void)
{
    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, EVENT_NAME);
    s_host = NULL;
    if (e)
    {
        SetEvent(e);
        CloseHandle(e);
    }
}

void WINAPI StartifyUseButton(BOOL use) { s_button = use; }

void WINAPI StartifyTakeStart(BOOL take) { InterlockedExchange(&s_start, take); }

void WINAPI StartifyOldBell(BOOL use)
{
    HANDLE e;
    if (InterlockedExchange(&s_bell, use) == use) return;
    e = OpenEventW(EVENT_MODIFY_STATE, FALSE, BELL_EVENT);
    if (!e) return;
    SetEvent(e);
    CloseHandle(e);
}

void WINAPI StartifyInfo(HookInfo *out) { *out = s_info; }

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_self = self;
        DisableThreadLibraryCalls(self);
        g_probeMsg = RegisterWindowMessageW(L"Startify.Probe");
        g_toggleMsg = RegisterWindowMessageW(L"Startify.Toggle");
    }
    return TRUE;
}
