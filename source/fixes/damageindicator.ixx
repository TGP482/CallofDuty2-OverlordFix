module;

#include <common.hxx>
#include <atomic>

export module damageindicator;

import common;
import logging;
import settings;

// CG_DrawDamageDirectionIndicators moves the arrow's centre to the screen but hands the quad over in
// 640x480 units, so the arrow keeps its 480 line size at every resolution. The quad is scaled with the
// screen, sized as the Xbox 360 draws it: the same units as pixels of its 720 line frame.

// CG_DrawDamageDirectionIndicators from its start.
static constexpr auto szDrawIndicatorsPattern = "A1 ? ? ? ? 83 EC 3C 85 C0 0F 84 ? ? ? ? 56 57 8D 74 24 0C E8";

// The screen scales loaded for the centre: x at +2, y at +0x1E.
static constexpr auto szScalesPattern = "D9 05 ? ? ? ? D8 CA D8 05 ? ? ? ? D8 05 ? ? ? ? D9 5C 24 10 8B 5C 24 10 D9 05";
static constexpr ptrdiff_t nScaleXOperand = 2;
static constexpr ptrdiff_t nScaleYOperand = 0x1E;

// The call to CG_DrawRotatedPic, the quad in EDX.
static constexpr auto szDrawPicPattern = "8D 54 24 3C E8 ? ? ? ? 83 C4 14 83 C6 0C";
static constexpr ptrdiff_t nDrawPicCall = 4;

static constexpr float fConsoleScale = 480.0f / 720.0f;

// Four corners, x then y.
static constexpr size_t nQuadFloats = 8;

static const float* pScaleX = nullptr;
static const float* pScaleY = nullptr;
static float aScaledQuad[nQuadFloats]{};

// The game's quad is reused for every arrow, so the scaled copy goes in its place.
static void DrawPic_Hook(SafetyHookContext& ctx)
{
    const auto* pQuad = reinterpret_cast<const float*>(ctx.edx);
    for (size_t i = 0; i < nQuadFloats; i += 2)
    {
        aScaledQuad[i] = pQuad[i] * *pScaleX * fConsoleScale;
        aScaledQuad[i + 1] = pQuad[i + 1] * *pScaleY * fConsoleScale;
    }

    ctx.edx = reinterpret_cast<uintptr_t>(aScaledQuad);
}

static SafetyHookMid DrawPicHook{};
static SafetyHookInline DrawIndicatorsHook{};
static std::atomic<bool> bHitIndicator = true;

static void __cdecl DrawIndicators_Hook()
{
    if (bHitIndicator)
        DrawIndicatorsHook.ccall<void>();
}

class DamageIndicator
{
public:
    DamageIndicator()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindBool(bHitIndicator, PREF_HITINDICATOR);

            auto drawIndicators = hook::pattern(szDrawIndicatorsPattern);
            auto scales = hook::pattern(szScalesPattern);
            auto drawPic = hook::pattern(szDrawPicPattern);
            if (drawIndicators.empty() || scales.empty() || drawPic.empty())
                return LogWarn("DamageIndicator: CG_DrawDamageDirectionIndicators not found");

            pScaleX = *scales.get_first<const float*>(nScaleXOperand);
            pScaleY = *scales.get_first<const float*>(nScaleYOperand);
            DrawPicHook = safetyhook::create_mid(drawPic.get_first(nDrawPicCall), DrawPic_Hook);
            DrawIndicatorsHook = safetyhook::create_inline(drawIndicators.get_first(), DrawIndicators_Hook);
        };
    }
} DamageIndicator;
