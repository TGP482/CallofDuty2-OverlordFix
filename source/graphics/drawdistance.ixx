module;

#include <common.hxx>

export module drawdistance;

import common;
import engine;
import logging;
import settings;

// The renderer's view setup (0x10025B10) reads r_lodScale into the one scale every LOD distance uses:
// xmodel LOD picks and their cull past the lowest LOD (characters, props, foliage), and static
// model culling. r_lodScale is a cheat dvar clamped at 1, so its load is pointed at our own
// dvar instead and 1/N pushes every LOD step and cull N times further.
static constexpr auto szLodScalePattern = "A1 ? ? ? ? 89 15 ? ? ? ? 8B 48 08 8B 15 ? ? ? ? 89 0D";

// mov eax, imm32 is the same length as the mov eax, [r_lodScale] it replaces.
static constexpr uint8_t nMovEaxImm = 0xB8;

static Dvar LodScale{ "r_lodScale" };

static void PatchLodScale()
{
    auto pattern = hook::module_pattern(hRenderer, szLodScalePattern);
    if (pattern.empty())
        return LogWarn("DrawDistance: r_lodScale load not found");

    uint8_t aPatch[5] = { nMovEaxImm };
    *reinterpret_cast<Dvar**>(aPatch + 1) = &LodScale;
    injector::WriteMemoryRaw(pattern.get_first(), aPatch, sizeof(aPatch), true);
}

class DrawDistance
{
public:
    DrawDistance()
    {
        OverlordFix::onInitEvent() += []()
        {
            ApplyAndWatch([]()
            {
                LodScale.fValue = 1.0f / OverlordFixSettings.GetInt(PREF_DRAWDISTANCE);
            });
        };

        // A fresh renderer on every vid_restart.
        OverlordFix::onRendererLoadEvent() += []()
        {
            PatchLodScale();
        };
    }
} DrawDistance;
