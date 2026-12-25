#include "pch.h"
#include "Core.h"
#include "Apps.h"
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")

namespace fs = std::filesystem;
using namespace winrt::Windows::Management::Deployment;
using winrt::Microsoft::UI::Dispatching::DispatcherQueue;

namespace st
{
    // ---- finding them

    static fs::path Programs(REFKNOWNFOLDERID id)
    {
        PWSTR p = nullptr;
        fs::path r;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
        CoTaskMemFree(p);
        return r;
    }

    std::vector<fs::path> StartFolders() { return { Programs(FOLDERID_CommonPrograms), Programs(FOLDERID_Programs) }; }

    // localized, "Administrative Tools" -> "Narzędzia administracyjne"
    static std::wstring DisplayName(fs::path const& p)
    {
        SHFILEINFOW info{};
        std::wstring name;
        if (SHGetFileInfoW(p.c_str(), 0, &info, sizeof(info), SHGFI_DISPLAYNAME)) name = info.szDisplayName;
        if (name.size() > 4 && Same(std::wstring_view(name).substr(name.size() - 4), L".lnk")) name.resize(name.size() - 4);
        return name.empty() ? p.stem().wstring() : name;
    }

    static time_t Created(fs::path const& p)
    {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
        ULARGE_INTEGER t{ { d.ftCreationTime.dwLowDateTime, d.ftCreationTime.dwHighDateTime } };
        return (time_t)(t.QuadPart / 10000000ULL - 11644473600ULL);
    }

    static AppPtr FromFile(fs::path const& p)
    {
        std::wstring ext = Lower(p.extension().wstring());
        if (ext != L".lnk" && ext != L".url" && ext != L".appref-ms") return nullptr;
        DWORD a = GetFileAttributesW(p.c_str());
        if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_HIDDEN)) return nullptr;
        auto app = std::make_shared<App>();
        app->path = p.wstring();
        app->title = DisplayName(p);
        app->added = Created(p);
        return app;
    }

    AppPtr AppFromFile(std::wstring const& path) { return FromFile(path); }

    // same shortcut for all users and for me shows up once
    static void Put(std::vector<AppPtr>& list, AppPtr const& app)
    {
        for (auto& a : list) if (a->folder == app->folder && Same(a->title, app->title)) { a = app; return; }
        list.push_back(app);
    }

    static bool ByTitle(AppPtr const& a, AppPtr const& b)
    {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a->title.c_str(), -1, b->title.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    }

    static void FindShortcuts(std::vector<AppPtr>& found)
    {
        std::error_code ec;
        for (auto& root : StartFolders())
        {
            for (auto it = fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
            {
                fs::path p = it->path();
                if (!it->is_directory(ec))
                {
                    if (auto a = FromFile(p)) Put(found, a);
                    continue;
                }
                std::wstring title = DisplayName(p);
                AppPtr dir;
                for (auto& a : found) if (a->folder && Same(a->title, title)) dir = a;
                bool fresh = !dir;
                if (fresh)
                {
                    dir = std::make_shared<App>();
                    dir->folder = true;
                    dir->title = title;
                    dir->path = p.wstring();
                }
                // w10 flattens subfolders into the top one
                std::error_code sub;
                for (auto f = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, sub); !sub && f != fs::recursive_directory_iterator(); f.increment(sub))
                    if (auto a = FromFile(f->path())) Put(dir->children, a);
                if (fresh && !dir->children.empty()) found.push_back(dir);
            }
            ec.clear();
        }
        for (auto& a : found) std::sort(a->children.begin(), a->children.end(), ByTitle);
    }

    // what windows itself shows in all apps, lowercase aumids
    static std::set<std::wstring> ShellApps()
    {
        std::set<std::wstring> all;
        winrt::com_ptr<IShellItem> folder;
        winrt::com_ptr<IEnumShellItems> items;
        if (FAILED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DONT_VERIFY, nullptr, IID_PPV_ARGS(folder.put())))) return all;
        if (FAILED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(items.put())))) return all;
        for (;;)
        {
            winrt::com_ptr<IShellItem> i;
            if (items->Next(1, i.put(), nullptr) != S_OK) return all;
            PWSTR id = nullptr;
            if (SUCCEEDED(i->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)) && id) all.insert(Lower(id));
            CoTaskMemFree(id);
        }
    }

    // AppListEntry="none" in the manifest, windows keeps those to itself
    static bool WantsToHide(std::wstring const& manifest, std::wstring const& id)
    {
        size_t app = manifest.find(L" Id=\"" + id + L"\"");
        if (app == std::wstring::npos) return false;
        return manifest.substr(app, manifest.find(L"</Application>", app) - app).find(L"AppListEntry=\"none\"") != std::wstring::npos;
    }

    static void FindPackages(std::vector<AppPtr>& found)
    {
        auto shell = ShellApps();
        std::wstring dropped;
        for (auto const& p : PackageManager().FindPackagesForUser(L""))
        {
            try
            {
                if (p.IsFramework() || p.IsResourcePackage() || p.IsStub()) continue;
                std::wstring manifest;
                for (auto const& e : p.GetAppListEntries())
                {
                    auto a = std::make_shared<App>();
                    a->title = e.DisplayInfo().DisplayName();
                    a->aumid = e.AppUserModelId();
                    a->family = p.Id().FamilyName();
                    a->added = winrt::clock::to_time_t(p.InstalledDate());
                    if (a->title.empty()) continue;
                    if (manifest.empty())
                    {
                        try { manifest = ReadFile(std::filesystem::path(std::wstring(p.InstalledPath())) / L"AppxManifest.xml"); }
                        catch (...) {}
                        if (manifest.empty()) manifest = L"?";
                    }
                    std::wstring low = Lower(a->aumid);
                    // click to do says its a normal app but the real menu hides it anyway
                    if ((!shell.empty() && !shell.contains(low)) || WantsToHide(manifest, a->aumid.substr(a->aumid.find(L'!') + 1)) || low.find(L"clicktodo") != std::wstring::npos)
                    {
                        dropped += L" " + a->aumid;
                        continue;
                    }
                    found.push_back(a);
                }
            }
            catch (...) {}  // half removed packages throw on almost everything
        }
        static std::wstring last;
        if (dropped != last) Log(L"hidden apps:" + dropped);
        last = dropped;
    }

    std::vector<AppPtr> FindApps()
    {
        ULONGLONG begin = GetTickCount64();
        std::vector<AppPtr> found, store;
        // packages are the slow half
        std::thread packages([&store]
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            try { FindPackages(store); }
            catch (...) { LogError(L"packages"); }
            CoUninitialize();
        });
        try { FindShortcuts(found); }
        catch (...) { LogError(L"shortcuts"); }
        ULONGLONG links = GetTickCount64() - begin;
        packages.join();
        found.insert(found.end(), store.begin(), store.end());
        static bool once = (Log(L"app list took " + std::to_wstring(GetTickCount64() - begin) + L" ms, shortcuts " + std::to_wstring(links)), true);
        (void)once;
        std::sort(found.begin(), found.end(), ByTitle);
        return found;
    }

    // ---- pins of the real start menu

    // start2.bin itself is scrambled, powershell can export it as json
    static bool ExportPins(std::vector<std::wstring>& ids)
    {
        fs::path out = CacheFolder() / L"pins.json";
        std::error_code ec;
        fs::create_directories(out.parent_path(), ec);
        fs::remove(out, ec);
        std::wstring quoted;
        for (wchar_t c : out.wstring()) quoted += c == L'\'' ? L"\'\'" : std::wstring(1, c);
        wchar_t sys[MAX_PATH]{};
        GetSystemDirectoryW(sys, MAX_PATH);
        std::wstring exe = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        std::wstring cmd = L"\"" + exe + L"\" -NoProfile -NonInteractive -Command \"Export-StartLayout -Path '" + quoted + L"'\"";
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
        WaitForSingleObject(pi.hProcess, 30000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);

        std::wstring text = ReadFile(out);
        fs::remove(out, ec);
        winrt::Windows::Data::Json::JsonObject root{ nullptr };
        if (!winrt::Windows::Data::Json::JsonObject::TryParse(text, root) || !root.HasKey(L"pinnedList")) return false;
        for (auto const& v : root.GetNamedArray(L"pinnedList"))
        {
            if (v.ValueType() != winrt::Windows::Data::Json::JsonValueType::Object) continue;
            auto o = v.GetObject();
            std::wstring link(o.GetNamedString(L"desktopAppLink", L"")), app(o.GetNamedString(L"packagedAppId", L""));
            if (!link.empty())
            {
                wchar_t full[1024]{};
                ExpandEnvironmentStringsW(link.c_str(), full, 1024);
                ids.push_back(full);
            }
            else if (!app.empty()) ids.push_back(app);
        }
        return !ids.empty();
    }

    void WatchSystemPins(std::function<void(std::vector<std::wstring>, std::vector<std::wstring>)> changed)
    {
        std::thread([changed]
        {
            winrt::init_apartment();
            fs::path dir = CacheFolder().parent_path() / L"Packages\\Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy\\LocalState";
            fs::path file = dir / L"start2.bin", known = CacheFolder() / L"pins.txt";
            HANDLE h = FindFirstChangeNotificationW(dir.c_str(), FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);
            if (h == INVALID_HANDLE_VALUE) { Log(L"no real start menu to watch"); return; }

            std::error_code ec;
            bool first = !fs::exists(known, ec);
            fs::file_time_type seen{};
            int tries = 0;
            // pinned while we were off
            if (!first && fs::last_write_time(known, ec) >= fs::last_write_time(file, ec)) seen = fs::last_write_time(file, ec);
            for (;;)
            {
                auto now = fs::last_write_time(file, ec);
                std::vector<std::wstring> ids;
                if (!ec && now != seen)
                {
                    seen = now;
                    bool ok = false;
                    try { ok = ExportPins(ids); }
                    catch (...) { LogError(L"system pins"); }
                    if (!ok)
                    {
                        // the file can be half written, or powershell isnt in the mood
                        Log(L"couldnt read the pins of the real start menu, try " + std::to_wstring(++tries));
                        if (tries < 5)
                        {
                            seen = {};
                            Sleep(2000);
                            continue;
                        }
                    }
                    else
                    {
                        std::vector<std::wstring> before, added, removed;
                        std::wstringstream in(ReadFile(known));
                        for (std::wstring l; std::getline(in, l);) if (!l.empty()) before.push_back(l);
                        auto minus = [](auto& a, auto& b, auto& to)
                        {
                            for (auto& x : a) if (std::none_of(b.begin(), b.end(), [&](auto& y) { return Same(x, y); })) to.push_back(x);
                        };
                        minus(ids, before, added);
                        minus(before, ids, removed);
                        tries = 0;
                        if (!first) Log(L"real start menu changed, " + std::to_wstring(ids.size()) + L" pins, +" + std::to_wstring(added.size()) + L" -" + std::to_wstring(removed.size()));
                        std::wstring text;
                        for (auto& i : ids) text += i + L"\n";
                        WriteFile(known, text);
                        if (first) Log(L"real start menu has " + std::to_wstring(ids.size()) + L" pins, watching");
                        // nobody pins ten things at once, thats windows resetting its layout
                        else if (added.size() + removed.size() > 5) Log(L"too many pins changed at once, leaving them");
                        else if (!added.empty() || !removed.empty()) changed(added, removed);
                        first = false;
                    }
                }
                tries = 0;
                if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) return;
                FindNextChangeNotification(h);
                while (WaitForSingleObject(h, 400) == WAIT_OBJECT_0) FindNextChangeNotification(h);
            }
        }).detach();
    }

    static std::future<std::vector<AppPtr>> g_early;

    void FindAppsEarly()
    {
        g_early = std::async(std::launch::async, []
        {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            std::vector<AppPtr> found;
            try { found = FindApps(); }
            catch (...) { LogError(L"app list"); }
            CoUninitialize();
            return found;
        });
    }

    std::vector<AppPtr> TakeEarly() { return g_early.valid() ? g_early.get() : std::vector<AppPtr>{}; }

    // # digits, & symbols, rest as is so Ż stays Ż
    std::wstring Letter(std::wstring_view title)
    {
        if (title.empty()) return L"&";
        wchar_t c = title[0];
        if (IsCharAlphaNumericW(c) && !IsCharAlphaW(c)) return L"#";
        if (!IsCharAlphaW(c)) return L"&";
        CharUpperBuffW(&c, 1);
        return std::wstring(1, c);
    }

    // ---- icons

    struct Pixels { int w = 0, h = 0; std::vector<BYTE> data; };

    static bool Extract(std::wstring const& name, int size, Pixels& out)
    {
        winrt::com_ptr<IShellItemImageFactory> factory;
        if (FAILED(SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(factory.put())))) return false;
        HBITMAP bmp = nullptr;
        if (FAILED(factory->GetImage({ size, size }, SIIGBF_ICONONLY, &bmp)) || !bmp) return false;

        BITMAP info{};
        GetObjectW(bmp, sizeof(info), &info);
        out.w = info.bmWidth;
        out.h = abs(info.bmHeight);
        out.data.resize((size_t)out.w * out.h * 4);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = out.w;
        bi.bmiHeader.biHeight = -out.h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        HDC dc = GetDC(nullptr);
        int lines = GetDIBits(dc, bmp, 0, out.h, out.data.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        DeleteObject(bmp);
        if (!lines) return false;

        // ancient icons have no alpha at all
        bool alpha = false;
        for (size_t i = 3; i < out.data.size(); i += 4) if (out.data[i]) { alpha = true; break; }
        if (!alpha) for (size_t i = 3; i < out.data.size(); i += 4) out.data[i] = 255;

        // the shell gives straight alpha for some and premultiplied for others. xaml wants the second one
        bool straight = false;
        for (size_t i = 0; i < out.data.size() && !straight; i += 4) straight = std::max({ out.data[i], out.data[i + 1], out.data[i + 2] }) > out.data[i + 3];
        if (straight)
            for (size_t i = 0; i < out.data.size(); i += 4)
                for (int k = 0; k < 3; k++) out.data[i + k] = (BYTE)((out.data[i + k] * out.data[i + 3] + 127) / 255);
        return true;
    }

    static winrt::com_ptr<IWICBitmapFrameDecode> OpenPicture(IWICImagingFactory* wic, fs::path const& file, UINT& w, UINT& h)
    {
        winrt::com_ptr<IWICBitmapDecoder> dec;
        winrt::com_ptr<IWICBitmapFrameDecode> frame;
        if (FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put()))) return nullptr;
        if (FAILED(dec->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&w, &h))) return nullptr;
        return frame;
    }

    bool PictureSize(fs::path const& file, UINT& w, UINT& h)
    {
        winrt::com_ptr<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())))) return false;
        return OpenPicture(wic.get(), file, w, h) && w && h;
    }

    // the yellow one from the real start menu, explorer has a paler one
    static bool FolderIcon(int size, Pixels& out)
    {
        winrt::com_ptr<IWICImagingFactory> wic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())))) return false;
        wchar_t win[MAX_PATH]{};
        GetWindowsDirectoryW(win, MAX_PATH);
        std::vector<fs::path> files;
        std::error_code ec;
        for (auto f = fs::recursive_directory_iterator(fs::path(win) / L"SystemApps" / L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy", fs::directory_options::skip_permission_denied, ec); !ec && f != fs::recursive_directory_iterator(); f.increment(ec))
        {
            std::wstring n = Lower(f->path().filename().wstring());
            if (n.starts_with(L"unplatedfolder") && n.ends_with(L".png") && n.find(L"contrast") == std::wstring::npos) files.push_back(f->path());
        }
        // ours comes last, only 24 px
        files.push_back(ExeFolder() / L"Folder.png");

        // the smallest one thats big enough, or just the biggest
        fs::path best;
        UINT bestW = 0;
        for (auto& f : files)
        {
            UINT w = 0, h = 0;
            if (!OpenPicture(wic.get(), f, w, h) || w != h) continue;
            bool fits = w >= (UINT)size, had = bestW >= (UINT)size;
            if (!bestW || (fits && (!had || w < bestW)) || (!fits && !had && w > bestW)) { best = f; bestW = w; }
        }
        if (!bestW) return false;
        UINT w, h;
        auto frame = OpenPicture(wic.get(), best, w, h);
        winrt::com_ptr<IWICFormatConverter> pm;
        winrt::com_ptr<IWICBitmapScaler> fit;
        if (!frame || FAILED(wic->CreateFormatConverter(pm.put())) || FAILED(pm->Initialize(frame.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
        if (FAILED(wic->CreateBitmapScaler(fit.put())) || FAILED(fit->Initialize(pm.get(), size, size, WICBitmapInterpolationModeFant))) return false;
        out.w = out.h = size;
        out.data.resize((size_t)size * size * 4);
        if (FAILED(fit->CopyPixels(nullptr, size * 4, (UINT)out.data.size(), out.data.data()))) return false;
        Log(L"folder icon " + best.wstring());
        return true;
    }

    // exactly the pixels that end up on screen, xaml scaling makes them crusty
    static bool ExtractSharp(std::wstring const& name, int size, Pixels& out)
    {
        if (name == L"*folder") return FolderIcon(size, out) || ExtractSharp(Programs(FOLDERID_Programs).wstring(), size, out);
        // 24s rarely exist in icons, 48 cut in half looks way better
        bool half = size * 2 <= 48;
        if (!Extract(name, half ? size * 2 : size, out)) return false;
        if (!half || out.w != size * 2 || out.h != size * 2) return true;
        Pixels s;
        s.w = s.h = size;
        s.data.resize((size_t)size * size * 4);
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                for (int k = 0; k < 4; k++)
                {
                    auto at = [&](int dx, int dy) { return (int)out.data[((size_t)(y * 2 + dy) * out.w + x * 2 + dx) * 4 + k]; };
                    s.data[((size_t)y * size + x) * 4 + k] = (BYTE)((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
                }
        out = std::move(s);
        return true;
    }

    static DispatcherQueue g_ui{ nullptr };
    static std::mutex g_gate;
    static std::condition_variable g_wake;
    static double g_scale = 1;
    using IconKey = std::pair<std::wstring, int>;
    static std::deque<IconKey> g_queue;
    // ui thread only
    static std::map<IconKey, muxm::ImageSource> g_ready;
    static std::map<IconKey, std::vector<std::function<void(muxm::ImageSource const&)>>> g_waiting;

    static std::map<std::wstring, winrt::Windows::UI::Color> g_colors;

    // average like in directstart, but vivid pixels count more so chrome isnt a gray mush
    static winrt::Windows::UI::Color Vivid(Pixels const& px)
    {
        double r = 0, g = 0, b = 0, sum = 0;
        double bins[12]{};
        auto each = [&](auto&& use)
        {
            for (size_t i = 0; i < px.data.size(); i += 4)
            {
                double al = px.data[i + 3];
                if (al < 40) continue;
                double B = px.data[i] / al, G = px.data[i + 1] / al, R = px.data[i + 2] / al;
                double mx = std::max({ R, G, B }), mn = std::min({ R, G, B }), d = mx - mn;
                double hue = d < 0.02 ? 0 : mx == R ? std::fmod((G - B) / d + 6, 6) : mx == G ? (B - R) / d + 2 : (R - G) / d + 4;
                double sat = mx > 0 ? d / mx : 0;
                use(R, G, B, al / 255 * (0.02 + sat * sat * mx), (int)(hue * 2) % 12, sat);
            }
        };
        each([&](double, double, double, double w, int bin, double sat) { if (sat > 0.15) bins[bin] += w; });
        int best = (int)(std::max_element(bins, bins + 12) - bins);
        bool gray = bins[best] < 1;
        each([&](double R, double G, double B, double w, int bin, double sat)
        {
            int away = std::abs(bin - best);
            if (!gray && (sat <= 0.15 || std::min(away, 12 - away) > 1)) return;
            r += R * w; g += G * w; b += B * w; sum += w;
        });
        if (sum <= 0) return { 255, 128, 128, 128 };
        auto c = [&](double v) { return (BYTE)std::clamp(std::lround(v / sum * 255), 0l, 255l); };
        return { 255, c(r), c(g), c(b) };
    }

    winrt::Windows::UI::Color IconColor(std::wstring const& name)
    {
        auto it = g_colors.find(name);
        return it == g_colors.end() ? winrt::Windows::UI::Color{ 255, 128, 128, 128 } : it->second;
    }

    static void IconDone(IconKey const& name, Pixels const& px)
    {
        muxm::ImageSource result{ nullptr };
        if (px.w > 0)
        {
            muxm::Imaging::WriteableBitmap b(px.w, px.h);
            memcpy(b.PixelBuffer().data(), px.data.data(), px.data.size());
            b.Invalidate();
            result = b;
            g_colors[name.first] = Vivid(px);
        }
        g_ready.insert_or_assign(name, result);
        auto waiting = std::move(g_waiting[name]);
        g_waiting.erase(name);
        for (auto& w : waiting) w(result);
    }

    static void IconWorker()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (;;)
        {
            IconKey name;
            {
                std::unique_lock lock(g_gate);
                g_wake.wait(lock, [] { return !g_queue.empty(); });
                name = g_queue.front();
                g_queue.pop_front();
            }
            auto px = std::make_shared<Pixels>();
            if (!ExtractSharp(name.first, name.second, *px)) px->w = 0;
            g_ui.TryEnqueue([name, px]
            {
                try { IconDone(name, *px); }
                catch (...) { LogError(L"icon " + name.first); }
            });
        }
    }

    void SetIconThread(DispatcherQueue const& ui, double scale)
    {
        g_scale = scale;
        g_ui = ui;
        std::thread(IconWorker).detach();
    }

    void WantIcon(std::wstring const& id, int dips, std::function<void(muxm::ImageSource const&)> done)
    {
        IconKey name{ id, (int)std::lround(dips * g_scale) };
        auto it = g_ready.find(name);
        if (it != g_ready.end()) { done(it->second); return; }
        auto& waiting = g_waiting[name];
        waiting.push_back(std::move(done));
        if (waiting.size() > 1) return;
        std::lock_guard lock(g_gate);
        g_queue.push_back(name);
        g_wake.notify_one();
    }

    // ---- running

    void Run(std::wstring const& target, bool admin, std::wstring const& args)
    {
        // some shell extensions take ages, not on the ui thread
        AllowSetForegroundWindow(ASFW_ANY);
        std::thread([=]
        {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHELLEXECUTEINFOW x{ sizeof(x) };
            x.fMask = SEE_MASK_NOASYNC;
            x.lpVerb = admin ? L"runas" : nullptr;
            x.lpFile = target.c_str();
            x.lpParameters = args.empty() ? nullptr : args.c_str();
            x.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&x) && GetLastError() != ERROR_CANCELLED) Log(L"couldnt open " + target);
            CoUninitialize();
        }).detach();
    }

    void Launch(std::wstring const& path, std::wstring const& aumid, bool admin)
    {
        if (!aumid.empty()) Run(L"shell:AppsFolder\\" + aumid);
        else if (!path.empty()) Run(path, admin);
    }

    void ShowInExplorer(std::wstring const& path)
    {
        if (!path.empty()) Run(L"explorer.exe", false, L"/select,\"" + path + L"\"");
    }

    bool FromStore(std::wstring const& family)
    {
        if (family.empty()) return false;
        try
        {
            for (auto const& p : PackageManager().FindPackagesForUser(L"", family))
                if (p.SignatureKind() == winrt::Windows::ApplicationModel::PackageSignatureKind::Store) return true;
        }
        catch (...) {}
        return false;
    }

    // ---- taskbar pins

    static std::wstring Hex(HRESULT hr)
    {
        wchar_t t[16];
        swprintf_s(t, L"0x%08x", (unsigned)hr);
        return t;
    }

    // undocumented, same thing firefox uses. explorer itself pins through it too
    static const CLSID TaskbandPin = { 0x90AA3A4E, 0x1CBA, 0x4233, { 0xB8, 0xBB, 0x53, 0x57, 0x73, 0xD4, 0x84, 0x49 } };

    struct __declspec(uuid("0DD79AE2-D156-45D4-9EEB-3B549769E940")) PinnedList : IUnknown
    {
        virtual HRESULT __stdcall EnumObjects(void**) = 0;
        virtual HRESULT __stdcall GetPinnableInfo(void*, int, void**, void**, PWSTR*, INT*) = 0;
        virtual HRESULT __stdcall IsPinnable(void*, int) = 0;
        virtual HRESULT __stdcall Resolve(HWND, ULONG, PCIDLIST_ABSOLUTE, PIDLIST_ABSOLUTE*) = 0;
        virtual HRESULT __stdcall LegacyModify(PCIDLIST_ABSOLUTE, PCIDLIST_ABSOLUTE) = 0;
        virtual HRESULT __stdcall GetChangeCount(ULONG*) = 0;
        virtual HRESULT __stdcall IsPinned(PCIDLIST_ABSOLUTE) = 0;
        virtual HRESULT __stdcall GetPinnedItem(PCIDLIST_ABSOLUTE, PIDLIST_ABSOLUTE*) = 0;
        virtual HRESULT __stdcall GetAppIDForPinnedItem(PCIDLIST_ABSOLUTE, PWSTR*) = 0;
        virtual HRESULT __stdcall ItemChangeNotify(PCIDLIST_ABSOLUTE, PCIDLIST_ABSOLUTE) = 0;
        virtual HRESULT __stdcall UpdateForRemovedItemsAsNecessary() = 0;
        virtual HRESULT __stdcall PinShellLink(PCWSTR, IShellLinkW*) = 0;
        virtual HRESULT __stdcall GetPinnedItemForAppID(PCWSTR, PIDLIST_ABSOLUTE*) = 0;
        virtual HRESULT __stdcall Modify(PCIDLIST_ABSOLUTE unpin, PCIDLIST_ABSOLUTE pin, int caller) = 0;
    };

    struct PinTarget
    {
        winrt::com_ptr<PinnedList> list;
        PIDLIST_ABSOLUTE id = nullptr;
        PinTarget(std::wstring const& path, std::wstring const& aumid)
        {
            if (FAILED(CoCreateInstance(TaskbandPin, nullptr, CLSCTX_INPROC_SERVER, __uuidof(PinnedList), list.put_void()))) return;
            SHParseDisplayName((aumid.empty() ? path : L"shell:AppsFolder\\" + aumid).c_str(), nullptr, &id, 0, nullptr);
        }
        ~PinTarget() { CoTaskMemFree(id); }
        bool Pinned() { return list && id && list->IsPinned(id) == S_OK; }
    };

    bool OnTaskbar(std::wstring const& path, std::wstring const& aumid) { return PinTarget(path, aumid).Pinned(); }

    void ToggleTaskbar(std::wstring const& path, std::wstring const& aumid)
    {
        PinTarget t(path, aumid);
        if (!t.list || !t.id) { Log(L"no taskbar pinning here"); return; }
        constexpr int Explorer = 4;
        if (t.Pinned())
        {
            // the taskbar has its own copy of the shortcut
            PIDLIST_ABSOLUTE own = nullptr;
            t.list->GetPinnedItem(t.id, &own);
            HRESULT hr = t.list->Modify(own ? own : t.id, nullptr, Explorer);
            CoTaskMemFree(own);
            Log(L"taskbar unpin " + Hex(hr) + L", still there " + std::to_wstring(t.Pinned()));
            return;
        }
        HRESULT hr = t.list->Modify(nullptr, t.id, Explorer);
        // newer builds say ok and do nothing
        if (!t.Pinned() && aumid.empty())
        {
            Log(L"taskbar pin " + Hex(hr) + L", trying with the link");
            winrt::com_ptr<IShellLinkW> link;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))) && SUCCEEDED(link.as<IPersistFile>()->Load(path.c_str(), STGM_READ)))
                hr = t.list->PinShellLink(DisplayName(path).c_str(), link.get());
        }
        Log(L"taskbar pin " + Hex(hr) + L", there " + std::to_wstring(t.Pinned()));
    }

    void UninstallPackage(std::wstring const& family)
    {
        std::thread([family]
        {
            winrt::init_apartment();
            try
            {
                PackageManager m;
                std::vector<winrt::hstring> names;
                for (auto const& p : m.FindPackagesForUser(L"", family)) names.push_back(p.Id().FullName());
                for (auto& n : names) m.RemovePackageAsync(n).get();
            }
            catch (...) { LogError(L"uninstall " + family); }
        }).detach();
    }

    // ---- usage

    static fs::path UsageFile() { return UserFolder() / L"Usage.txt"; }

    void Usage::Load()
    {
        std::wstringstream in(ReadFile(UsageFile()));
        for (std::wstring line; std::getline(in, line);)
        {
            while (!line.empty() && line.back() == L'\r') line.pop_back();
            size_t tab = line.find(L'\t');
            if (tab != std::wstring::npos) own[Lower(line.substr(tab + 1))] = _wtoi(line.c_str());
        }
    }

    void Usage::Launched(std::wstring const& id)
    {
        if (id.empty()) return;
        own[Lower(id)]++;
        std::wstring out;
        for (auto& [k, v] : own) out += std::to_wstring(v) + L"\t" + k + L"\r\n";
        WriteFile(UsageFile(), out);
    }

    static void Swap(std::wstring& s, std::wstring_view what, std::wstring const& with)
    {
        size_t at = s.find(what);
        if (at != std::wstring::npos) s.replace(at, what.size(), with);
    }

    std::map<std::wstring, int> Usage::Counts() const
    {
        auto result = own;
        auto roots = StartFolders();
        for (auto part : { L"{F4E57C4B-2036-45F0-A9AB-443BCFE33D9F}", L"{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}" })
        {
            HKEY key;
            std::wstring sub = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\") + part + L"\\Count";
            if (RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
            for (DWORD i = 0;; i++)
            {
                wchar_t name[1024];
                BYTE data[256];
                DWORD n = 1024, size = sizeof(data);
                LSTATUS r = RegEnumValueW(key, i, name, &n, nullptr, nullptr, data, &size);
                if (r == ERROR_MORE_DATA) continue;
                if (r != ERROR_SUCCESS) break;
                int runs = size >= 8 ? *(int*)(data + 4) : 0;
                if (runs <= 0) continue;
                // names are rot13
                for (wchar_t* c = name; *c; c++)
                {
                    if (*c >= 'a' && *c <= 'z') *c = (wchar_t)((*c - 'a' + 13) % 26 + 'a');
                    else if (*c >= 'A' && *c <= 'Z') *c = (wchar_t)((*c - 'A' + 13) % 26 + 'A');
                }
                std::wstring id(name);
                Swap(id, L"{0139D44E-6AFE-49F2-8690-3DAFCAE6FFB8}", roots[0].wstring());
                Swap(id, L"{A77F5D77-2E2B-44C3-A6A2-ABA601054A51}", roots[1].wstring());
                result[Lower(id)] += runs;
            }
            RegCloseKey(key);
        }
        return result;
    }
}
