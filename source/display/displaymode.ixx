module;

#include <common.hxx>
#include <atomic>

export module displaymode;

import common;
import engine;
import logging;
import settings;

enum DisplayMode
{
    DISPLAY_FULLSCREEN = 1,
    DISPLAY_BORDERLESS = 2,
    DISPLAY_WINDOWED = 3,
};

// R_CreateWindow's CreateWindowExA call, its arguments as they sit on the stack.
struct CreateWindowArgs
{
    DWORD nExStyle;
    const char* szClass;
    const char* szTitle;
    DWORD nStyle;
    int32_t nX;
    int32_t nY;
    int32_t nWidth;
    int32_t nHeight;
};

static constexpr auto szCreateWindowPattern = "55 68 ? ? ? ? 68 ? ? ? ? 57 FF 15 ? ? ? ? 85 C0 5F 89 06";
static constexpr ptrdiff_t nCreateWindowCall = 12;
static constexpr ptrdiff_t nCreateWindowResult = 18;

static std::atomic<HWND> hGameWindow = nullptr;

export HWND GameWindow()
{
    return hGameWindow;
}

// The game makes its own window topmost in fullscreen, so nothing can come in front of it after Alt+Tab.
// Borderless is the windowed device in a popup covering the monitor; Present scales r_mode up to it.
static void CreateWindow_Hook(SafetyHookContext& ctx)
{
    auto* pArgs = reinterpret_cast<CreateWindowArgs*>(ctx.esp);
    pArgs->nExStyle &= ~WS_EX_TOPMOST;

    const auto nMode = COD2FixSettings.GetInt(PREF_DISPLAYMODE);
    if (nMode == DISPLAY_BORDERLESS)
    {
        MONITORINFO monitor{ sizeof(monitor) };
        const POINT origin{ pArgs->nX, pArgs->nY };
        GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &monitor);

        pArgs->nExStyle = 0;
        pArgs->nStyle = WS_POPUP;
        pArgs->nX = monitor.rcMonitor.left;
        pArgs->nY = monitor.rcMonitor.top;
        pArgs->nWidth = monitor.rcMonitor.right - monitor.rcMonitor.left;
        pArgs->nHeight = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
    }

    LogInfo("DisplayMode: mode {} window {}x{} at {},{} style {:08X} exstyle {:08X}", nMode, pArgs->nWidth,
        pArgs->nHeight, pArgs->nX, pArgs->nY, pArgs->nStyle, pArgs->nExStyle);
}

static void HookWindow()
{
    static HMODULE hHooked = nullptr;
    if (hHooked == hRenderer)
        return;

    hHooked = hRenderer;
    auto pattern = hook::module_pattern(hRenderer, szCreateWindowPattern);
    if (pattern.empty())
        return LogWarn("DisplayMode: CreateWindowExA call not found");

    auto* pCall = pattern.get_first(nCreateWindowCall);
    auto* pResult = pattern.get_first(nCreateWindowResult);

    // Leaked on purpose, like every renderer hook: the dll can unload under it.
    new SafetyHookMid(safetyhook::create_mid(pCall, CreateWindow_Hook));
    new SafetyHookMid(safetyhook::create_mid(pResult, [](SafetyHookContext& ctx)
    {
        hGameWindow = reinterpret_cast<HWND>(ctx.eax);
    }));
}

class DisplayModeSetting
{
public:
    DisplayModeSetting()
    {
        // r_fullscreen latches, so a change applies on the next vid_restart like the game's own option.
        ApplyToDvar("r_fullscreen", [](Dvar* pFullscreen)
        {
            pFullscreen->bValue = COD2FixSettings.GetInt(PREF_DISPLAYMODE) == DISPLAY_FULLSCREEN;
        });

        COD2Fix::onRendererLoadEvent() += []()
        {
            HookWindow();
        };
    }
} DisplayModeSetting;
