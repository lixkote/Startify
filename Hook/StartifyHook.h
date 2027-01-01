#pragma once
#include <windows.h>

// what went on inside explorer, also good for logs
typedef struct
{
    LONG state;          // HOOK_*
    HRESULT hr;
    DWORD thread;        // explorer thread that worked, or the last one tried
    DWORD attempts;
    DWORD rva;           // ShowStartView inside twinui.pcshell.dll
    LONG hits;           // how many times start was asked for
    LONG lastMethod;
    LONG lastFlags;
    WCHAR where[64];     // dll the launcher vtable was in
} HookInfo;

#define HOOK_PENDING   0
#define HOOK_OK        1
#define HOOK_NO_SHELL  -1   // no taskbar, explorer isnt running
#define HOOK_NO_COM    -2   // immersive shell didnt answer
#define HOOK_PROXY     -3   // got a com proxy, wrong thread
#define HOOK_ODD_CODE  -4   // vtable doesnt look like it should, better not touch it
#define HOOK_PATCH     -5   // minhook said no
#define HOOK_BUSY      -6   // previous startify is still being cleaned up
#define HOOK_TIMEOUT   -7
#define HOOK_ARCH      -8   // explorer is arm64, we are x64

// between explorer and a tray flyout thats about to disappear
#define SLIDE_ASK 0xB571
#define SLIDE_GO  0xB572
#define SLIDE_HAS 0xB573
#define SLIDE_YES 0x57A7
#define SLIDE_MS  190

// posts "Startify.Toggle" to host whenever windows wants to show start
__declspec(dllexport) int WINAPI StartifyInstall(HWND host);
__declspec(dllexport) void WINAPI StartifyRemove(void);
// also load StartifyButton.dll into explorer, call before StartifyInstall
__declspec(dllexport) void WINAPI StartifyUseButton(BOOL use);
// speech bubble instead of the bell on startallbacks taskbar, works right away
__declspec(dllexport) void WINAPI StartifyOldBell(BOOL use);
// off gives the stock menu back, the rest keeps working. works right away
__declspec(dllexport) void WINAPI StartifyTakeStart(BOOL take);
__declspec(dllexport) void WINAPI StartifyInfo(HookInfo *out);
