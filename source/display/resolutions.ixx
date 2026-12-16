module;

#include <common.hxx>
#include <format>

export module resolutions;

import common;
import engine;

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

// As r_mode names it.
export std::string DesktopResolutionName()
{
    const auto mode = DesktopMode();
    return std::format("{}x{}", mode.dmPelsWidth, mode.dmPelsHeight);
}

// As r_displayRefresh names it.
export std::string DesktopRefreshRateName()
{
    return std::format("{} Hz", DesktopMode().dmDisplayFrequency);
}

static int32_t DesktopResolution(const char** ppNames, int32_t nDefault)
{
    return FindName(ppNames, DesktopResolutionName(), nDefault);
}

static int32_t DesktopRefreshRate(const char** ppNames, int32_t nDefault)
{
    return FindName(ppNames, DesktopRefreshRateName(), nDefault);
}

// Without it Windows stretches the game window at high DPI scaling.
static void EnableDpiAwareness()
{
    using SetContext_t = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const auto SetContext = reinterpret_cast<SetContext_t>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));

    if (SetContext)
        SetContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    else
        SetProcessDPIAware();
}

class Resolutions
{
public:
    Resolutions()
    {
        OverlordFix::onInitEvent() += []()
        {
            EnableDpiAwareness();
            SetEnumDefault("r_mode", DesktopResolution);
            SetEnumDefault("r_displayRefresh", DesktopRefreshRate);
        };
    }
} Resolutions;
