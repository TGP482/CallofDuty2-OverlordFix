module;

#include <common.hxx>

export module skipintro;

import common;
import engine;
import logging;
import settings;

// Com_Init queues the logo videos while com_introPlayed is 0, and loads the renderer before it checks.
class SkipIntro
{
public:
    SkipIntro()
    {
        COD2Fix::onRendererLoadEvent() += []()
        {
            if (!COD2FixSettings.GetInt(PREF_SKIPINTRO))
                return;

            auto* pIntroPlayed = FindDvar("com_introPlayed");
            if (pIntroPlayed)
                pIntroPlayed->bValue = true;

            LogInfo("SkipIntro: com_introPlayed {}", static_cast<void*>(pIntroPlayed));
        };
    }
} SkipIntro;
