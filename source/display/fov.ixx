module;

#include <common.hxx>
#include <chrono>

export module fov;

import common;
import engine;
import logging;
import settings;

// cg_fov stays the game's: 80, or what a script zooms to, as the Higgins boat explosion at Pointe du Hoc does
// with 55. The view reads this copy instead, the player's fov with the script's zoom on top.

// The fov blend for aiming down sights loads the cg_fov dvar.
static constexpr auto szViewFovPattern = "A1 ? ? ? ? D9 40 08 8B 81 2C 03 00 00 85 C0";
static constexpr ptrdiff_t nViewFovOperand = 1;

// CG_CalcFov divides the new fov by cg_fov for the look speed.
static constexpr auto szLookSpeedPattern = "8B 0D ? ? ? ? A3 ? ? ? ? D8 71 08";
static constexpr ptrdiff_t nLookSpeedOperand = 2;

// Binoculars take a fixed 55 at the end of the blend, which zooms out when the view is narrower.
static constexpr auto szBinocularsPattern = "F6 C4 03 74 08 DD D8 D9 05";
static constexpr ptrdiff_t nBinocularsOperand = 9;

static constexpr float fStockFov = 80.0f;
static constexpr float fBinocularsFov = 55.0f;
static constexpr float fHalfDegToRad = 0.0087266462f;
static constexpr float fZoomOutSeconds = 1.0f;

// Longer than any frame: a level or a save loaded in between.
static constexpr std::chrono::milliseconds nViewGap{ 250 };

static const Dvar* pScriptFov = nullptr;
static Dvar playerFov{};
static Dvar* pPlayerFov = &playerFov;
static float fBinoculars = fBinocularsFov;

static SafetyHookMid ViewFovHook{};

// The setting the next view is built from, swapped for the view weapon's own pass.
export Pref eFovSetting = PREF_FIELDOFVIEW;

export float PlayerFov()
{
    return playerFov.fValue;
}

// Scripts set cg_fov in one step. Zooming back out is eased, zooming in is left as the script has it.
static float ScriptFov()
{
    using Clock = std::chrono::steady_clock;
    static Clock::time_point lastView{};
    static Clock::time_point easeStart{};
    static float fFrom = fStockFov;
    static float fTarget = fStockFov;
    static float fCurrent = fStockFov;

    const auto now = Clock::now();
    const auto bLoaded = now - lastView > nViewGap;
    const auto fScript = pScriptFov ? pScriptFov->fValue : fStockFov;
    lastView = now;

    if (bLoaded || fScript < fCurrent)
    {
        fFrom = fScript;
        fTarget = fScript;
    }
    else if (fScript != fTarget)
    {
        fFrom = fCurrent;
        fTarget = fScript;
        easeStart = now;
    }

    const auto fSeconds = std::chrono::duration<float>(now - easeStart).count();
    const auto fTime = (std::min)(fSeconds / fZoomOutSeconds, 1.0f);
    fCurrent = std::lerp(fFrom, fTarget, fTime * fTime * (3.0f - 2.0f * fTime));
    return fCurrent;
}

static float WithScriptZoom(float fFov)
{
    const auto fScript = ScriptFov();
    if (fScript == fStockFov)
        return fFov;

    const auto fZoom = std::tan(fScript * fHalfDegToRad) / std::tan(fStockFov * fHalfDegToRad);
    return std::atan(std::tan(fFov * fHalfDegToRad) * fZoom) / fHalfDegToRad;
}

static void ViewFov_Hook(SafetyHookContext&)
{
    playerFov.fValue = WithScriptZoom(OverlordFixSettings.GetFloat(eFovSetting));
    fBinoculars = (std::min)(fBinocularsFov, playerFov.fValue);
}

static void InstallHooks()
{
    auto viewFov = hook::pattern(szViewFovPattern);
    auto lookSpeed = hook::pattern(szLookSpeedPattern);
    if (viewFov.empty() || lookSpeed.empty())
        return LogWarn("Fov: CG_CalcFov not found");

    injector::WriteMemory(viewFov.get_first(nViewFovOperand), &pPlayerFov, true);
    injector::WriteMemory(lookSpeed.get_first(nLookSpeedOperand), &pPlayerFov, true);
    ViewFovHook = safetyhook::create_mid(viewFov.get_first(), ViewFov_Hook);

    auto binoculars = hook::pattern(szBinocularsPattern);
    if (!binoculars.empty())
        injector::WriteMemory(binoculars.get_first(nBinocularsOperand), &fBinoculars, true);
}

class Fov
{
public:
    Fov()
    {
        playerFov.fValue = fStockFov;

        WatchDvar("cg_fov", [](Dvar* pDvar)
        {
            pScriptFov = pDvar;
        });

        OverlordFix::onInitEvent() += []()
        {
            InstallHooks();
        };
    }
} Fov;
