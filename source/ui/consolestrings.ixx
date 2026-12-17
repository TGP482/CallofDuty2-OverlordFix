module;

#include <common.hxx>

export module consolestrings;

import common;
import controller;
import engine;
import prompts;
import settings;

// Lines the Xbox 360 version words differently, as its own localized strings have them. Checkpoint Reached
// goes with the Console HUD Scale, in every language. The pad's lines are English only: the pickups say Hold, as
// the pad's use is a held reload, and take &&1, filled with the +activate key, as the PC's own lines do.
// The pregame's click prompts become Press START, which clicks it. Moscow's tutorial names the mouse, all
// four move keys and a toggle for the sight, where the pad has its sticks and a held trigger.

static constexpr int32_t nLanguageEnglish = 0;

struct ConsoleString
{
    const char* szReference;
    const char* szText;
};

static bool IsConsoleHud()
{
    return OverlordFixSettings.GetInt(PREF_HUDSCALE) != 0;
}

static const ConsoleString aStrings[] =
{
    { "PLATFORM_PICKUPNEWWEAPON", "Hold &&1 to pick up" },
    { "PLATFORM_SWAPWEAPONS", "Hold &&1 to swap for" },
    { "MENU_CLICK_TO_START_THE_MISSION", "Press START" },
    { "MENU_CLICK_TO_CONTINUE", "Press START" },
    { "MOSCOW_PLATFORM_USE_TO_LOOK_AROUND", "Use the [[{+lookup}]] to turn and look around." },
    { "MOSCOW_PLATFORM_USE_TO_MOVE", "Use the [[{+forward}]] to move around." },
    { "MOSCOW_PLATFORM_TOGGLE_ADS", "Hold [[{+speed}]] to aim down your sight." },
};

static const Dvar* pLanguage = nullptr;

static __declspec(naked) void ReturnToCaller()
{
    __asm ret
}

static void Answer(SafetyHookContext& ctx, const char* szText)
{
    ctx.eax = reinterpret_cast<uintptr_t>(szText);
    ctx.eip = reinterpret_cast<uintptr_t>(&ReturnToCaller);
}

static void GetString_Hook(SafetyHookContext& ctx)
{
    const auto* szReference = reinterpret_cast<const char*>(ctx.eax);
    if (!szReference)
        return;

    // The PC ships the 360's line in each language but never uses it, so the lookup goes on with its name.
    if (IsConsoleHud() && _stricmp(szReference, "EXE_GAMESAVED") == 0)
    {
        ctx.eax = reinterpret_cast<uintptr_t>("EXE_CHECKPOINT_REACHED");
        return;
    }

    if (const auto* szKey = ScriptKeyText(szReference))
        return Answer(ctx, szKey);

    if (!IsPadActive() || !pLanguage || pLanguage->nValue != nLanguageEnglish)
        return;

    for (const auto& string : aStrings)
    {
        if (_stricmp(szReference, string.szReference) == 0)
            return Answer(ctx, string.szText);
    }
}

static SafetyHookMid GetStringHook{};

class ConsoleStrings
{
public:
    ConsoleStrings()
    {
        WatchDvar("loc_language", [](Dvar* pDvar)
        {
            pLanguage = pDvar;
        });

        OverlordFix::onInitEvent() += []()
        {
            if (auto* pGetString = FindGetString())
                GetStringHook = safetyhook::create_mid(pGetString, GetString_Hook);
        };
    }
} ConsoleStrings;
