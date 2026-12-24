#pragma once
#include "Model.h"

namespace st
{
    // background thread
    std::vector<AppPtr> FindApps();
    // starts the first search before theres any window, TakeEarly waits for it. empty the second time
    void FindAppsEarly();
    std::vector<AppPtr> TakeEarly();
    AppPtr AppFromFile(std::wstring const& path);
    // tells what got pinned or unpinned in the real start menu. ids like in App::Id
    void WatchSystemPins(std::function<void(std::vector<std::wstring>, std::vector<std::wstring>)> changed);
    std::wstring Letter(std::wstring_view title);
    std::vector<std::filesystem::path> StartFolders();

    // ui thread. icons come from the shell on a worker, done gets called back on the ui thread
    void WantIcon(std::wstring const& name, int dips, std::function<void(muxm::ImageSource const&)> done);
    void SetIconThread(winrt::Microsoft::UI::Dispatching::DispatcherQueue const& ui, double scale);

    // the color people would name if you asked them about this icon. ui thread
    winrt::Windows::UI::Color IconColor(std::wstring const& name);

    void Run(std::wstring const& target, bool admin = false, std::wstring const& args = {});
    void Launch(std::wstring const& path, std::wstring const& aumid, bool admin);
    void ShowInExplorer(std::wstring const& path);
    // false when windows cant open it as a picture
    bool PictureSize(std::filesystem::path const& file, UINT& w, UINT& h);
    bool FromStore(std::wstring const& family);
    // ui thread, taskband pin wants an sta
    bool OnTaskbar(std::wstring const& path, std::wstring const& aumid);
    void ToggleTaskbar(std::wstring const& path, std::wstring const& aumid);
    void UninstallPackage(std::wstring const& family);

    // most used, explorers own counters plus whatever got launched from here
    class Usage
    {
    public:
        void Load();
        void Launched(std::wstring const& id);
        std::map<std::wstring, int> Counts() const;   // lowercase ids

    private:
        std::map<std::wstring, int> own;
    };
}
