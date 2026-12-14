module;

#include <common.hxx>

export module aniso;

import common;
import engine;
import logging;
import settings;

// The renderer clamps r_anisotropy to the device limit and reprograms every sampler once it is marked modified.
// Below 2 it falls back to plain linear filtering.
static void ApplyAnisotropy(Dvar* pAnisotropy)
{
    pAnisotropy->nValue = OverlordFixSettings.GetInt(PREF_ANISOTROPICFILTERING);
    pAnisotropy->bModified = true;

    LogInfo("Aniso: r_anisotropy {}", pAnisotropy->nValue);
}

class AnisotropicFiltering
{
public:
    AnisotropicFiltering()
    {
        ApplyToDvar("r_anisotropy", ApplyAnisotropy);
    }
} AnisotropicFiltering;
