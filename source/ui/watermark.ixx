module;

#include <common.hxx>

export module watermark;

import common;
import fpscounter;

// "Overlord Fix V2" bottom left while the front end menus are up, in the HUD font like the FPS counter.

// SCR_DrawScreenField reads the client state, then the key catchers.
static constexpr auto szClientStatePattern = "A1 ? ? ? ? 83 F8 05 75 18 6A 00 6A 00 68";
static constexpr auto szKeyCatchersPattern = "F6 05 ? ? ? ? 08 74 0E 83 3D ? ? ? ? 01 74 05";

static constexpr int32_t nStateActive = 4;
static constexpr int32_t nCatcherUi = 8;

// Its top left on a frame 480 high: the FPS counter's margin, one line up from the bottom.
static constexpr float fLeft = 8.0f;
static constexpr float fTop = 457.0f;

static constexpr auto szWatermark = "Overlord Fix " rsc_Version;

static const int32_t* pClientState = nullptr;
static const int32_t* pKeyCatchers = nullptr;

class Watermark
{
public:
    Watermark()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto clientState = hook::pattern(szClientStatePattern);
            auto keyCatchers = hook::pattern(szKeyCatchersPattern);
            if (clientState.empty() || keyCatchers.empty())
                return;

            pClientState = *clientState.get_first<const int32_t*>(1);
            pKeyCatchers = *keyCatchers.get_first<const int32_t*>(2);
        };

        OverlordFix::onOverlayEvent() += []()
        {
            if (pClientState && *pClientState != nStateActive && (*pKeyCatchers & nCatcherUi))
                DrawHudText(szWatermark, fLeft, fTop, false);
        };
    }
} Watermark;
