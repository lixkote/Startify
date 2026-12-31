#pragma once
#include "Core.h"

namespace st
{
    // w11 controls in the w10 tray flyouts that startallback brings back, and the action center from 21996. the work is done by
    // StartifyFlyouts.dll inside ShellExperienceHost, this only gets it there
    class Flyouts
    {
    public:
        static Flyouts& Get();
        void Apply();       // reads the settings
        void Stop();

    private:
        HWND marker = nullptr;
        int what = 0;
        std::atomic<int> run = 0;
        static void Inject(int mine);
    };
}
