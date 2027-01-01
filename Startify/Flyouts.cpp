#include "pch.h"
#include "Flyouts.h"
#include <tlhelp32.h>

namespace fs = std::filesystem;

namespace st
{
    Flyouts& Flyouts::Get()
    {
        static Flyouts f;
        return f;
    }

    // ---- getting into ShellExperienceHost

    // apps from the store cant read our folder or write anywhere, this one file they can
    static bool Allow(fs::path const& file, const wchar_t* rights)
    {
        std::wstring s = L"D:P(A;;FA;;;OW)(A;;FA;;;SY)(A;;FA;;;BA)(A;;" + std::wstring(rights) + L";;;AC)(A;;" + rights + L";;;S-1-15-2-2)";
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(s.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
        bool ok = SetFileSecurityW(file.c_str(), DACL_SECURITY_INFORMATION, sd);
        LocalFree(sd);
        return ok;
    }

    static DWORD FindShellHost()
    {
        DWORD session = 0, found = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W e{ sizeof(e) };
        for (BOOL ok = Process32FirstW(snap, &e); ok && !found; ok = Process32NextW(snap, &e))
        {
            DWORD s = 0;
            if (Same(e.szExeFile, L"ShellExperienceHost.exe") && ProcessIdToSessionId(e.th32ProcessID, &s) && s == session) found = e.th32ProcessID;
        }
        CloseHandle(snap);
        return found;
    }

    // name of our dll in there, empty when there is none
    static std::wstring LoadedIn(DWORD pid)
    {
        std::wstring found;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snap == INVALID_HANDLE_VALUE) return found;
        MODULEENTRY32W m{ sizeof(m) };
        for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m))
            if (Lower(m.szModule).starts_with(L"startifyflyouts")) found = m.szModule;
        CloseHandle(snap);
        return found;
    }

    static void Restart(DWORD pid)
    {
        HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!p) return;
        TerminateProcess(p, 0);
        CloseHandle(p);
    }

    // windows writes down where it crashed
    static std::wstring CrashPlace()
    {
        HANDLE log = OpenEventLogW(nullptr, L"Application");
        if (!log) return L"no event log";
        std::wstring found;
        std::vector<BYTE> buf(0x10000);
        DWORD got = 0, need = 0;
        for (int i = 0; i < 4 && found.empty() && ReadEventLogW(log, EVENTLOG_BACKWARDS_READ | EVENTLOG_SEQUENTIAL_READ, 0, buf.data(), (DWORD)buf.size(), &got, &need); i++)
            for (DWORD at = 0; at < got && found.empty();)
            {
                auto e = (EVENTLOGRECORD*)(buf.data() + at);
                at += e->Length;
                if ((e->EventID & 0xffff) != 1000 || e->NumStrings < 8 || e->TimeGenerated + 60 < (DWORD)time(nullptr)) continue;
                std::vector<PCWSTR> s;
                auto p = (PCWSTR)((BYTE*)e + e->StringOffset);
                for (int k = 0; k < e->NumStrings; k++, p += wcslen(p) + 1) s.push_back(p);
                if (Same(s[0], L"ShellExperienceHost.exe")) found = std::wstring(s[3]) + L"+" + s[7] + L", " + s[6];
            }
        CloseEventLog(log);
        return found.empty() ? L"nothing in the event log" : found;
    }

    // every flyout has its own window and thread there
    static std::set<DWORD> ThreadsOf(DWORD pid, bool poke)
    {
        std::set<DWORD> all;
        for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Windows.UI.Core.CoreWindow", nullptr));)
        {
            DWORD owner = 0, thread = GetWindowThreadProcessId(h, &owner);
            if (owner != pid) continue;
            all.insert(thread);
            if (poke) PostMessageW(h, WM_NULL, 0, 0);
        }
        return all;
    }

    void Flyouts::Inject(int mine)
    {
        std::error_code ec;
        fs::path from = ExeFolder() / L"StartifyFlyouts.dll";
        if (!fs::exists(from, ec)) { Log(L"no StartifyFlyouts.dll"); return; }
        // a copy, so a new build isnt blocked by the one thats loaded
        fs::path dll = CacheFolder() / (L"StartifyFlyouts-" + std::to_wstring(fs::last_write_time(from, ec).time_since_epoch().count()) + L".dll");
        if (!fs::exists(dll, ec))
        {
            for (auto& f : fs::directory_iterator(CacheFolder(), ec))
                if (f.path().filename().wstring().starts_with(L"StartifyFlyouts-")) { std::error_code no; fs::remove(f.path(), no); }
            fs::copy_file(from, dll, ec);
        }
        if (!Allow(dll, L"0x1200a9")) { Log(L"couldnt let ShellExperienceHost read our dll"); return; }

        HMODULE lib = LoadLibraryW(dll.c_str());
        auto proc = lib ? (HOOKPROC)GetProcAddress(lib, "StartifyFlyoutsHook") : nullptr;
        if (!proc) { Log(L"odd StartifyFlyouts.dll"); return; }

        // it comes and goes, windows starts it when something needs it
        DWORD done = 0;
        int died = 0;
        for (auto& run = Get().run; run == mine; Sleep(50))
        {
            DWORD pid = FindShellHost();
            if (pid && pid == done)
            {
                // nothing to do until it goes away. the next one has to be caught before it shows anything
                HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                while (p && run == mine && WaitForSingleObject(p, 300) == WAIT_TIMEOUT);
                DWORD code = 0;
                if (p && run == mine && GetExitCodeProcess(p, &code))
                {
                    wchar_t text[80];
                    swprintf_s(text, L"ShellExperienceHost %u is gone, 0x%08x", pid, code);
                    Log(text);
                    // crashes only, windows closes it by itself too
                    died = code >= 0xc0000000 ? died + 1 : 0;
                    if (code >= 0xc0000000)
                        std::thread([]
                        {
                            Sleep(4000);
                            try { Log(L"it crashed in " + CrashPlace()); }
                            catch (...) {}
                        }).detach();
                }
                if (p) CloseHandle(p);
                else Sleep(1000);
                done = 0;
                continue;
            }
            if (!pid) continue;
            // the action center is the one that likes to fall over, the flyouts can go on without it
            wchar_t title[MAX_PATH + 2]{};
            if (HWND m = Get().marker; died >= 2 && m && GetWindowTextW(m, title, MAX_PATH + 2) && (title[0] - L'0') % 4 == 3)
            {
                Log(L"the old action center doesnt want to, off until restart");
                title[0] = L'1';
                SetWindowTextW(m, title);
                died = 0;
            }
            if (died >= 3) { Log(L"ShellExperienceHost keeps dying, tray stuff is off until restart"); return; }
            std::wstring old = LoadedIn(pid);
            if (Same(old, dll.filename().wstring())) { done = pid; continue; }
            if (!old.empty())
            {
                // one from an older startify, windows starts a fresh process by itself
                Restart(pid);
                continue;
            }
            std::vector<HHOOK> hooks;
            DWORD error = 0;
            for (DWORD t : ThreadsOf(pid, false))
            {
                if (HHOOK k = SetWindowsHookExW(WH_GETMESSAGE, proc, lib, t)) hooks.push_back(k);
                else error = GetLastError();
            }
            // windows freezes it when nothing is open, so this can take until the first click
            bool in = false;
            for (int i = 0; i < 500 && run == mine && !in && !hooks.empty(); i++)
            {
                ThreadsOf(pid, true);
                Sleep(20);
                in = Same(LoadedIn(pid), dll.filename().wstring());
            }
            for (auto k : hooks) UnhookWindowsHookEx(k);
            static bool told;
            if (in || !told)
            {
                wchar_t text[120];
                swprintf_s(text, L"tray flyouts in ShellExperienceHost %u: %d, %zu threads, error %u", pid, in, hooks.size(), error);
                Log(text);
                told = !in;
            }
            if (in) done = pid;
        }
    }

    // ---- on and off

    void Flyouts::Apply()
    {
        int want = (Config::Get().Flag(L"TrayFlyouts") ? 1 : 0) | (Config::Get().Flag(L"OldActionCenter") ? 2 : 0);
        if (want & 2 && Config::Get().Flag(L"DockedActionCenter")) want |= 4;
        if (want == what) return;
        bool had = what;
        Stop();
        // a clean one for the new settings, windows starts it by itself
        if (DWORD pid = had ? FindShellHost() : 0; pid && !LoadedIn(pid).empty()) Restart(pid);
        what = want;
        if (!want) return;

        // the dll does its thing while this window exists, the title tells it what to do and where to log
        std::error_code ec;
        fs::create_directories(CacheFolder(), ec);
        fs::path log = ExeFolder() / L"flyouts.log";
        // new one for every start of startify, a crash in there should survive changing a setting
        static std::ios::openmode how = std::ios::trunc;
        if (!std::ofstream(log, how)) std::ofstream(log = CacheFolder() / L"flyouts.log", how);
        how = std::ios::app;
        Allow(log, L"0x12019f");
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"StartifyFlyouts";
        RegisterClassW(&wc);
        marker = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, (std::to_wstring(want) + log.wstring()).c_str(), WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
        std::thread([mine = ++run]
        {
            try { Inject(mine); }
            catch (...) { LogError(L"flyouts"); }
        }).detach();
    }

    void Flyouts::Stop()
    {
        if (!marker) return;
        run++;
        DestroyWindow(marker);
        marker = nullptr;
        // without the window the dll does nothing and its there for the next time. only the action center has to go
        DWORD pid = what & 2 ? FindShellHost() : 0;
        if (pid && !LoadedIn(pid).empty()) Restart(pid);
        what = 0;
    }
}
