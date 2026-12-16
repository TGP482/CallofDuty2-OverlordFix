module;

#include <common.hxx>

export module maxdefaults;

import common;
import engine;
import logging;
import resolutions;

// On the first boot the game picks its settings from configure.csv, a list of 2005 graphics cards. Newer ones
// get 1024x768 at best, and many match an old card by number. Every setting it picks is maxed out instead,
// except anti aliasing, which stays off.

struct Setting
{
    const char* szName;
    const char* szValue;
};

static constexpr Setting aMaxSettings[]
{
    { "r_rendererPreference", "none" },
    { "r_aaSamples", "1" },
    { "r_textureMode", "anisotropic" },
    { "r_picmip_manual", "1" },
    { "r_picmip", "0" },
    { "r_picmip_bump", "0" },
    { "r_picmip_spec", "0" },
    { "r_zFeather", "1" },
    { "r_depthPrepassModels", "1" },
    { "r_glow", "1" },
    { "r_distortion", "1" },
    { "r_dlightLimit", "8" },
    { "sc_enable", "1" },
    { "fx_sort", "1" },
    { "cg_marks", "1" },
    { "cg_brass", "1" },
    { "ai_corpseCount", "64" },
    { "g_useGear", "1" },

    // Cut down versions of the levels, for slow machines.
    { "scr_duhoc_assault_drones", "2" },
    { "scr_elalamein_fxlevel", "2" },
    { "scr_88ridge_fxlevel", "2" },
    { "scr_duhoc_assault_fast", "0" },
    { "scr_duhoc_defend_fast", "0" },
    { "scr_rhine_fast", "0" },
    { "scr_silotown_minspec", "0" },
    { "scr_hill400defend_minspec", "0" },
    { "scr_moscow_fx", "0" },
    { "scr_moscow_drones", "0" },
    { "scr_88ridge_fast", "0" },
    { "scr_demolition_fast", "0" },
    { "scr_toujane_ride_fast", "0" },
};

// Saved in config.cfg, so settings the player lowers later stay that way.
static constexpr auto szDoneDvar = "overlordfix_maxed";
static constexpr uint16_t nArchiveFlag = 1;

// The end of the game's own setup, ahead of its check for settings that need vid_restart.
static constexpr auto szConfiguredPattern = "81 E6 FF FF FF 0F 46 56 E8 ? ? ? ? 8B 84 24 30 02 00 00";

static SafetyHookMid ConfiguredHook{};

static void ApplyMaxSettings()
{
    for (const auto& setting : aMaxSettings)
        SetDvarAsPlayer(setting.szName, setting.szValue);

    const auto resolution = DesktopResolutionName();
    SetDvarAsPlayer("r_mode", resolution.c_str());
    SetDvarAsPlayer("r_displayRefresh", DesktopRefreshRateName().c_str());

    if (auto* pDone = SetDvarText(szDoneDvar, "1"))
        pDone->nFlags |= nArchiveFlag;

    LogInfo("MaxDefaults: settings maxed out at {}", resolution);
}

// All three as configure.csv and configure.cfg leave them, so nothing the player picked is replaced.
static bool HasGamePicks()
{
    const auto mode = UnregisteredText("r_mode");
    const auto bLowMode = mode == "640x480" || mode == "800x600" || mode == "1024x768";
    return bLowMode && UnregisteredText("r_textureMode") == "bilinear" && UnregisteredText("r_picmip_manual") == "0";
}

// The first boot's setup runs before the mod is loaded, later ones go through the hook.
static void Start()
{
    if (UnregisteredText(szDoneDvar).empty() && HasGamePicks())
        ApplyMaxSettings();

    auto configured = hook::pattern(szConfiguredPattern);
    if (configured.empty())
        return LogWarn("MaxDefaults: the game's setup was not found");

    ConfiguredHook = safetyhook::create_mid(configured.get_first(), [](SafetyHookContext&)
    {
        ApplyMaxSettings();
    });
}

class MaxDefaults
{
public:
    MaxDefaults()
    {
        OverlordFix::onRendererLoadEvent() += []()
        {
            static std::once_flag flag;
            std::call_once(flag, Start);
        };
    }
} MaxDefaults;
