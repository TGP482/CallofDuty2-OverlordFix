module;

#include <common.hxx>
#include <atomic>

export module viewmodelfov;

import common;
import engine;
import logging;
import settings;

// The view weapon is drawn with the scene's projection inside a depth hack: its own near plane and a depth
// range ending at 0.2. While the hack is on the projection is scaled by the ratio of the two fovs' tangents,
// which is the projection a viewmodel fov of its own would give. Effects bolted to the view weapon, such as
// the muzzle flash, are drawn in the world at its tags, so those are moved across the view by the same ratio.

static constexpr float fHalfDegToRad = 0.0087266462f;

// CG_CalcFov at its call to the function giving cg_fov blended toward the weapon's ADS zoom; ECX is passed on.
static constexpr auto szCalcFovPattern = "83 F8 04 7C 14 C7 05 ? ? ? ? 00 00 00 00 C7 05 ? ? ? ? 00 00 00 00 E8";
static constexpr ptrdiff_t nViewFovCall = 25;

// The view weapon placement copies refdef.vieworg, which viewaxis follows: forward, left, up.
static constexpr auto szViewOriginPattern = "A1 ? ? ? ? 8B 0D ? ? ? ? 8B 15 ? ? ? ? A3 ? ? ? ? A1 ? ? ? ? 89 0D";
static constexpr ptrdiff_t nViewOriginOperand = 1;

// FX_GetBoltOrientation(bolt, orientation): the bolt's entity first, the world origin first in the result.
static constexpr auto szBoltOrientationPattern = "83 EC 64 53 55 8B 6C 24 74 56 8B 74 24 74 8B 0E 57 8D 44 24 40 E8";

// Entity numbers the view weapon's pose is read for.
static constexpr int32_t nViewModelFirst = 0x800;
static constexpr int32_t nViewModelEnd = 0x880;

// The renderer's depth hack at its jump to the projection upload: EAX is the active matrix set's offset and
// the store before it writes projection[14].
static constexpr auto szDepthHackPattern = "A1 ? ? ? ? D9 44 24 04 69 C0 D0 0C 00 00 D9 E0 D9 98 ? ? ? ? E9";
static constexpr ptrdiff_t nDepthHackUpload = 23;
static constexpr ptrdiff_t nProjectionZOperand = 19;
static constexpr ptrdiff_t nProjectionZIndex = 14;

// R_SetDepthRange(min, max) from its start.
static constexpr auto szDepthRangePattern = "D9 44 24 04 D9 05 ? ? ? ? DA E9 DF E0 F6 C4 44 7A 13 D9 44 24 08";
static constexpr float fViewWeaponRange = 0.2f;

static std::atomic<float> fViewmodelFov = 80.0f;
static std::atomic<float> fScale = 1.0f;

static Dvar* pFovDvar = nullptr;
static void* pViewFov = nullptr;
static const float* pViewOrigin = nullptr;

static SafetyHookMid CalcFovHook{};
static SafetyHookInline BoltOrientationHook{};

// Backend thread only.
static float* pScaledProjection = nullptr;
static float fStockX = 0.0f;
static float fStockY = 0.0f;
static uintptr_t nProjectionBase = 0;

static float ViewFov(uintptr_t nEcx)
{
    auto* pFunction = pViewFov;
    float fFov = 0.0f;

    __asm
    {
        mov ecx, nEcx
        call pFunction
        fstp fFov
    }

    return fFov;
}

// Run again off the viewmodel setting, so the gun zooms with the world when aiming down the sight.
static void UpdateScale(SafetyHookContext& ctx)
{
    if (!pFovDvar)
        return;

    const auto fWorld = ViewFov(ctx.ecx);
    const auto fBase = pFovDvar->fValue;
    pFovDvar->fValue = fViewmodelFov;
    const auto fGun = ViewFov(ctx.ecx);
    pFovDvar->fValue = fBase;

    if (fWorld > 0.0f && fGun > 0.0f)
        fScale = std::tan(fWorld * fHalfDegToRad) / std::tan(fGun * fHalfDegToRad);
}

static float Dot(const float* pA, const float* pB)
{
    return pA[0] * pB[0] + pA[1] * pB[1] + pA[2] * pB[2];
}

// Sideways and up from the eye times the ratio, as the gun is drawn.
static void MoveWithGun(float* pOrigin)
{
    const float aOffset[3] = { pOrigin[0] - pViewOrigin[0], pOrigin[1] - pViewOrigin[1], pOrigin[2] - pViewOrigin[2] };
    const auto fExtra = fScale - 1.0f;

    for (int nAxis = 1; nAxis < 3; nAxis++)
    {
        const auto* pAxis = pViewOrigin + 3 + nAxis * 3;
        const auto fAlong = Dot(aOffset, pAxis) * fExtra;
        for (int i = 0; i < 3; i++)
            pOrigin[i] += pAxis[i] * fAlong;
    }
}

// Every frame for each bolted effect, from where it is spawned on.
static char __cdecl BoltOrientation_Hook(const int32_t* pBolt, float* pOrientation)
{
    const auto bFound = BoltOrientationHook.ccall<char>(pBolt, pOrientation);
    if (bFound && pBolt[0] >= nViewModelFirst && pBolt[0] < nViewModelEnd)
        MoveWithGun(pOrientation);

    return bFound;
}

static void ScaleProjection(SafetyHookContext& ctx)
{
    auto* pProjection = reinterpret_cast<float*>(ctx.eax + nProjectionBase);
    const auto fRatio = fScale.load();

    pScaledProjection = pProjection;
    fStockX = pProjection[0];
    fStockY = pProjection[5];
    pProjection[0] *= fRatio;
    pProjection[5] *= fRatio;
}

// Every way out of the depth hack sets a new depth range first, ahead of its own projection upload.
static void RestoreProjection(SafetyHookContext& ctx)
{
    const auto fMax = *reinterpret_cast<float*>(ctx.esp + 8);
    if (!pScaledProjection || fMax == fViewWeaponRange)
        return;

    pScaledProjection[0] = fStockX;
    pScaledProjection[5] = fStockY;
    pScaledProjection = nullptr;
}

static void HookRenderer()
{
    pScaledProjection = nullptr;

    auto depthHack = hook::module_pattern(hRenderer, szDepthHackPattern);
    auto depthRange = hook::module_pattern(hRenderer, szDepthRangePattern);
    if (depthHack.empty() || depthRange.empty())
        return LogWarn("ViewmodelFov: depth hack not found");

    const auto nProjectionZ = *depthHack.get_first<uintptr_t>(nProjectionZOperand);
    nProjectionBase = nProjectionZ - nProjectionZIndex * sizeof(float);

    // Leaked on purpose, like every renderer hook: the dll can unload under it.
    new SafetyHookMid(safetyhook::create_mid(depthHack.get_first(nDepthHackUpload), ScaleProjection));
    new SafetyHookMid(safetyhook::create_mid(depthRange.get_first(), RestoreProjection));
}

static void HookCgame()
{
    auto calcFov = hook::pattern(szCalcFovPattern);
    auto viewOrigin = hook::pattern(szViewOriginPattern);
    auto boltOrientation = hook::pattern(szBoltOrientationPattern);
    if (calcFov.empty() || viewOrigin.empty() || boltOrientation.empty())
        return LogWarn("ViewmodelFov: CG_CalcFov or the effect bolts not found");

    auto* pCall = calcFov.get_first<uint8_t>(nViewFovCall);
    pViewFov = pCall + 5 + *reinterpret_cast<int32_t*>(pCall + 1);
    pViewOrigin = *viewOrigin.get_first<const float*>(nViewOriginOperand);

    CalcFovHook = safetyhook::create_mid(pCall, UpdateScale);
    BoltOrientationHook = safetyhook::create_inline(boltOrientation.get_first(), BoltOrientation_Hook);
}

class ViewmodelFov
{
public:
    ViewmodelFov()
    {
        WatchDvar("cg_fov", [](Dvar* pDvar)
        {
            pFovDvar = pDvar;
        });

        OverlordFix::onInitEvent() += []()
        {
            BindFloat(fViewmodelFov, PREF_VIEWMODELFIELDOFVIEW);
            HookCgame();
        };

        OverlordFix::onRendererLoadEvent() += []()
        {
            HookRenderer();
        };
    }
} ViewmodelFov;
