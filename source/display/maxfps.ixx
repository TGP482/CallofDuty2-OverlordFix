module;

#include <common.hxx>
#include <atomic>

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

// Com_Frame, after it works out the engine's wait in EDI and right before its wait loop.
static constexpr auto szFrameWaitPattern = "BF 01 00 00 00 8B 2D ? ? ? ? E8 ? ? ? ? 8B 0D ? ? ? ? 3B C8";
static constexpr ptrdiff_t nFrameWait = 5;

// The engine waits whole milliseconds, so 240 ran at 250. The last of each wait is spun, timers can wake late.
static constexpr double fSpinSeconds = 0.001;

static std::atomic<int32_t> nTargetFps = 0;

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
    const auto nSetting = OverlordFixSettings.GetInt(PREF_MAXFRAMERATE);
    auto nFps = nSetting;

    if (nSetting == nMaxFpsDisplay)
        nFps = DisplayRefreshRate();

    pMaxFps->nValue = nFps;
    nTargetFps = nFps;
}

static int64_t Now()
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

static int64_t Frequency()
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart;
}

// Each frame is due one period after the last was; one that ran late starts the count again.
static void WaitForFrame(SafetyHookContext& ctx)
{
    static const auto hTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_ALL_ACCESS);
    static const auto nFrequency = Frequency();
    static const auto nSpin = static_cast<int64_t>(nFrequency * fSpinSeconds);
    static int64_t nLast = 0;

    const auto nFps = nTargetFps.load();
    if (nFps <= 0)
        return;

    const auto nPeriod = nFrequency / nFps;
    const auto nDue = nLast + nPeriod;
    auto nNow = Now();

    if (hTimer && nDue - nNow > nSpin)
    {
        // Relative due times are negative, in 100 ns units.
        LARGE_INTEGER due{};
        due.QuadPart = -(nDue - nNow - nSpin) * 10'000'000 / nFrequency;
        if (SetWaitableTimerEx(hTimer, &due, 0, nullptr, nullptr, nullptr, 0))
            WaitForSingleObject(hTimer, INFINITE);
    }

    while ((nNow = Now()) < nDue)
        YieldProcessor();

    nLast = nNow - nDue < nPeriod ? nDue : nNow;

    // The engine still needs a millisecond to pass, so no frame runs with no time.
    ctx.edi = 1;
}

static SafetyHookMid FrameWaitHook{};

class MaxFps
{
public:
    MaxFps()
    {
        ApplyToDvar("com_maxfps", ApplyMaxFps);

        OverlordFix::onInitEvent() += []()
        {
            auto frameWait = hook::pattern(szFrameWaitPattern);
            if (frameWait.empty())
                return LogWarn("MaxFps: Com_Frame wait not found, the cap stays in whole milliseconds");

            FrameWaitHook = safetyhook::create_mid(frameWait.get_first(nFrameWait), WaitForFrame);
        };
    }
} MaxFps;
