module;

#include <common.hxx>
#include <atomic>

export module focuspause;

import common;
import engine;
import logging;
import settings;

// The game's own pause, as its in game menu uses it: with cl_paused set the server stops running frames
// and S_Update pauses every sound and stream. Set while the game is in the background, and cleared on the
// way back only if it was set here, so a menu that paused the game first keeps its pause.

// Com_Frame from its start, once per main loop iteration.
static constexpr auto szComFramePattern = "55 56 57 E8 ? ? ? ? 8B 0D ? ? ? ? 8A 41 07 84 C0 74 13";

// SCR_DrawScreenField reads the client state.
static constexpr auto szClientStatePattern = "A1 ? ? ? ? 83 F8 05 75 18 6A 00 6A 00 68";
static constexpr int32_t nStateActive = 4;

// Keeps the paused game from spinning a core while nothing changes on screen.
static constexpr DWORD nPausedSleepMs = 10;

static std::atomic<bool> bPauseOnFocusLoss = true;
static const int32_t* pClientState = nullptr;
static bool bPausedHere = false;

static SafetyHookMid ComFrameHook{};

static bool IsInBackground()
{
    return *pClientState == nStateActive && !IsForeground();
}

static void UpdatePause(SafetyHookContext&)
{
    auto* pPaused = FindDvar("cl_paused");
    if (!pPaused)
        return;

    const auto bWanted = bPauseOnFocusLoss && IsInBackground();
    if (bWanted && !bPausedHere && pPaused->nValue == 0)
    {
        pPaused->nValue = 1;
        bPausedHere = true;
    }
    else if (!bWanted && bPausedHere)
    {
        pPaused->nValue = 0;
        bPausedHere = false;
    }

    if (bPausedHere)
        Sleep(nPausedSleepMs);
}

class FocusPause
{
public:
    FocusPause()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindBool(bPauseOnFocusLoss, PREF_PAUSEONFOCUSLOSS);

            auto comFrame = hook::pattern(szComFramePattern);
            auto clientState = hook::pattern(szClientStatePattern);
            if (comFrame.empty() || clientState.empty())
                return LogWarn("FocusPause: Com_Frame not found");

            pClientState = *clientState.get_first<const int32_t*>(1);
            ComFrameHook = safetyhook::create_mid(comFrame.get_first(), UpdatePause);
        };
    }
} FocusPause;
