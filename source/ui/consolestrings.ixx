module;

#include <common.hxx>

export module consolestrings;

import common;
import controller;
import engine;
import settings;

// Lines the Xbox 360 version words differently, as its own localized strings have them. Checkpoint Reached
// goes with the Console HUD, in every language. The pad's lines are English only: the pickups say Hold, as
// the pad's use is a held reload, and take &&1, filled with the +activate key, as the PC's own lines do.
// The pregame's click prompts become Press START, which clicks it.

// SEH_StringEd_GetString: the reference in EAX, the text back in EAX. Nothing is pushed yet at its start.
static constexpr auto szGetStringPattern = "83 EC 20 53 56 33 DB 8B C8 57 C7 44 24 28 0F 00 00 00";

static constexpr int32_t nLanguageEnglish = 0;

struct ConsoleString
{
    const char* szReference;
    const char* szText;
};

static bool IsConsoleHud()
{
    return OverlordFixSettings.GetInt(PREF_CONSOLEHUD) != 0;
}

static const ConsoleString aStrings[] =
{
    { "PLATFORM_PICKUPNEWWEAPON", "Hold &&1 to pick up" },
    { "PLATFORM_SWAPWEAPONS", "Hold &&1 to swap for" },
    { "MENU_CLICK_TO_START_THE_MISSION", "Press START" },
    { "MENU_CLICK_TO_CONTINUE", "Press START" },
};

static const Dvar* pLanguage = nullptr;

static __declspec(naked) void ReturnToCaller()
{
    __asm ret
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

    if (!IsPadActive() || !pLanguage || pLanguage->nValue != nLanguageEnglish)
        return;

    for (const auto& string : aStrings)
    {
        if (_stricmp(szReference, string.szReference) != 0)
            continue;

        ctx.eax = reinterpret_cast<uintptr_t>(string.szText);
        ctx.eip = reinterpret_cast<uintptr_t>(&ReturnToCaller);
        return;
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
            auto pattern = hook::pattern(szGetStringPattern);
            if (pattern.empty())
                return;

            GetStringHook = safetyhook::create_mid(pattern.get_first(), GetString_Hook);
        };
    }
} ConsoleStrings;
