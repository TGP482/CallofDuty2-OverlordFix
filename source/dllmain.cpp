#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <mutex>

import common;
import settings;

static void Init()
{
    OverlordFixSettings.ReadIniSettings();
    OverlordFix::onStartupPromptEvent().executeAll();
    OverlordFix::onInitEvent().executeAll();
}

extern "C" void __declspec(dllexport) InitializeASI()
{
    static std::once_flag flag;
    std::call_once(flag, Init);
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID)
{
    // UAL calls InitializeASI itself, other loaders do not.
    if (reason == DLL_PROCESS_ATTACH && !IsUALPresent())
        InitializeASI();

    if (reason == DLL_PROCESS_DETACH)
        OverlordFix::onShutdownEvent().executeAll();

    return TRUE;
}
