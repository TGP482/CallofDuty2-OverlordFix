module;

#include <common.hxx>
#include <format>

export module resolutions;

import common;
import engine;
import logging;

// r_mode and r_displayRefresh list every adapter mode from 640x480 up, but with nothing in config.cfg
// they fall back to the smallest. The desktop's own mode becomes the default instead.
static DEVMODEW DesktopMode()
{
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode);
    return mode;
}

static int32_t FindName(const char** ppNames, const std::string& name, int32_t nDefault)
{
    for (int32_t i = 0; ppNames[i]; i++)
    {
        if (name == ppNames[i])
            return i;
    }

    return nDefault;
}

static int32_t DesktopResolution(const char** ppNames, int32_t nDefault)
{
    const auto mode = DesktopMode();
    const auto nIndex = FindName(ppNames, std::format("{}x{}", mode.dmPelsWidth, mode.dmPelsHeight), nDefault);

    LogInfo("Resolutions: desktop {}x{} is r_mode {}", mode.dmPelsWidth, mode.dmPelsHeight, nIndex);
    return nIndex;
}

static int32_t DesktopRefreshRate(const char** ppNames, int32_t nDefault)
{
    const auto mode = DesktopMode();
    const auto nIndex = FindName(ppNames, std::format("{} Hz", mode.dmDisplayFrequency), nDefault);

    LogInfo("Resolutions: desktop {} Hz is r_displayRefresh {}", mode.dmDisplayFrequency, nIndex);
    return nIndex;
}

// Without it Windows stretches the game window at high DPI scaling.
static void EnableDpiAwareness()
{
    using SetContext_t = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const auto SetContext = reinterpret_cast<SetContext_t>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));

    const auto bAware = SetContext ? SetContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) : SetProcessDPIAware();
    LogInfo("Resolutions: DPI aware {}", bAware != FALSE);
}

class Resolutions
{
public:
    Resolutions()
    {
        COD2Fix::onInitEvent() += []()
        {
            EnableDpiAwareness();
            SetEnumDefault("r_mode", DesktopResolution);
            SetEnumDefault("r_displayRefresh", DesktopRefreshRate);
        };
    }
} Resolutions;
