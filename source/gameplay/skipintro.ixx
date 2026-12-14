module;

#include <common.hxx>

export module skipintro;

import common;
import engine;
import settings;

// Com_Init queues the logo videos while com_introPlayed is 0, and loads the renderer before it checks.
class SkipIntro
{
public:
    SkipIntro()
    {
        OverlordFix::onRendererLoadEvent() += []()
        {
            if (!OverlordFixSettings.GetInt(PREF_SKIPINTRO))
                return;

            if (auto* pIntroPlayed = FindDvar("com_introPlayed"))
                pIntroPlayed->bValue = true;
        };
    }
} SkipIntro;
