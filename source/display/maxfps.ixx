module;

#include <common.hxx>

export module maxfps;

import common;
import displaymode;
import engine;
import logging;
import settings;

// MaxFrameRate 1 follows the monitor; 0 and every other value go to com_maxfps as they are.
static constexpr int32_t nMaxFpsDisplay = 1;

// What EnumDisplaySettings answers for a display with no fixed rate.
static constexpr DWORD nUnknownRefreshRate = 1;
static constexpr int32_t nFallbackFps = 60;

// The game window's monitor, or the primary one before the renderer has made the window.
static int32_t DisplayRefreshRate()
{
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    const auto hMonitor = MonitorFromWindow(GameWindow(), MONITOR_DEFAULTTOPRIMARY);
    const auto* szDevice = GetMonitorInfoW(hMonitor, &monitor) ? monitor.szDevice : nullptr;

    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);

    if (!EnumDisplaySettingsW(szDevice, ENUM_CURRENT_SETTINGS, &mode) || mode.dmDisplayFrequency <= nUnknownRefreshRate)
        return nFallbackFps;

    return static_cast<int32_t>(mode.dmDisplayFrequency);
}

// com_maxfps is the engine's own limiter, where 0 means no cap.
static void ApplyMaxFps(Dvar* pMaxFps)
{
    const auto nSetting = COD2FixSettings.GetInt(PREF_MAXFRAMERATE);
    auto nFps = nSetting;

    if (nSetting == nMaxFpsDisplay)
        nFps = DisplayRefreshRate();

    pMaxFps->nValue = nFps;
    LogInfo("MaxFps: setting {} com_maxfps {}", nSetting, nFps);
}

class MaxFps
{
public:
    MaxFps()
    {
        ApplyToDvar("com_maxfps", ApplyMaxFps);
    }
} MaxFps;
