module;

#include <common.hxx>

export module fov;

import common;
import engine;
import logging;
import settings;

// cg_fov is registered 1 to 160 and read every frame without a clamp; aiming down sights blends from it.
static void ApplyFov(Dvar* pFov)
{
    pFov->fValue = OverlordFixSettings.GetFloat(PREF_FIELDOFVIEW);
    LogInfo("Fov: cg_fov {}", pFov->fValue);
}

class Fov
{
public:
    Fov()
    {
        ApplyToDvar("cg_fov", ApplyFov);
    }
} Fov;
