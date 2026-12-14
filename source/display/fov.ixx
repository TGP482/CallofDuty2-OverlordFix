module;

#include <common.hxx>
#include <atomic>

export module fov;

import common;
import engine;
import logging;
import settings;

// Dvar_SetVariant, the dvar in EAX and the new value on the stack. Level starts reset cg_fov to 80
// and save loads write back what the save held, both through here.
static constexpr auto szSetVariantPattern = "81 EC 0C 04 00 00 53 55 8B AC 24 1C 04 00 00 56 57 8B BC 24 "
    "20 04 00 00 8B F0";

static Dvar* pFov = nullptr;
static std::atomic<float> fFov = 0.0f;
static SafetyHookMid SetVariantHook{};

// cg_fov is registered 1 to 160 and read every frame without a clamp; aiming down sights blends from it.
static void ApplyFov(Dvar* pDvar)
{
    fFov = OverlordFixSettings.GetFloat(PREF_FIELDOFVIEW);
    pDvar->fValue = fFov;
    pFov = pDvar;
    LogInfo("Fov: cg_fov {}", pDvar->fValue);
}

static void SetVariant_Hook(SafetyHookContext& ctx)
{
    if (pFov && reinterpret_cast<Dvar*>(ctx.eax) == pFov)
        *reinterpret_cast<float*>(ctx.esp + 4) = fFov;
}

class Fov
{
public:
    Fov()
    {
        ApplyToDvar("cg_fov", ApplyFov);

        OverlordFix::onInitEvent() += []()
        {
            auto setVariant = hook::pattern(szSetVariantPattern);
            if (setVariant.empty())
                return LogWarn("Fov: Dvar_SetVariant not found");

            SetVariantHook = safetyhook::create_mid(setVariant.get_first(), SetVariant_Hook);
        };
    }
} Fov;
