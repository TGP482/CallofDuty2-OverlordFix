module;

#include <common.hxx>

export module msaa;

import common;
import engine;
import logging;
import settings;

// r_aaSamples goes straight into the present parameters; the renderer steps it down until the device
// accepts it. Its range stops at 4, so 8 is written past it. Applies on the next vid_restart.
static void ApplyMsaa(Dvar* pSamples)
{
    pSamples->nValue = (std::max)(OverlordFixSettings.GetInt(PREF_MSAA), 1);
    LogInfo("Msaa: r_aaSamples {}", pSamples->nValue);
}

class Msaa
{
public:
    Msaa()
    {
        ApplyToDvar("r_aaSamples", ApplyMsaa);
    }
} Msaa;
