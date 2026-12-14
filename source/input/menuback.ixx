module;

#include <common.hxx>
#include <bitset>

export module menuback;

import common;
import logging;

// Right click and Backspace back out of menus as Escape does. Typing in a field and capturing a bind
// keep both keys as they are.

// CL_KeyEvent from its start: the key in EAX, down first on the stack.
static constexpr auto szKeyEventPattern = "81 EC 00 04 00 00 53 55 8B AC 24 0C 04 00 00 56 8B D8 57 8D 34 5B";

// SCR_DrawScreenField reads the key catchers.
static constexpr auto szKeyCatchersPattern = "F6 05 ? ? ? ? 08 74 0E 83 3D ? ? ? ? 01 74 05";

// Menu_HandleKey reads g_waitingForKey at its start and g_editingField after.
static constexpr auto szWaitingForKeyPattern = "55 8B EC 83 E4 F8 81 EC 04 03 00 00 A1";
static constexpr auto szEditingFieldPattern = "8B 0D ? ? ? ? 85 C9 74 70 85 C0 74 6C 8B 75 10";

static constexpr int32_t nCatcherConsole = 1;
static constexpr int32_t nCatcherUi = 8;

static constexpr uint32_t nKeyEscape = 27;
static constexpr uint32_t nKeyBackspace = 127;
static constexpr uint32_t nKeyMouse2 = 201;
static constexpr size_t nKeyCount = 256;

struct MenuState
{
    const int32_t* pKeyCatchers;
    const int32_t* pWaitingForKey;
    const int32_t* pEditingField;
};

static MenuState menu{};

// A key that went down as Escape comes up as Escape, or the engine keeps Escape held.
static std::bitset<nKeyCount> aSentAsEscape{};

static bool IsBackKey(uint32_t nKey)
{
    return nKey == nKeyBackspace || nKey == nKeyMouse2;
}

static bool IsMenuTakingBack()
{
    const auto nCatchers = *menu.pKeyCatchers;
    const auto bMenu = (nCatchers & nCatcherUi) && !(nCatchers & nCatcherConsole);
    return bMenu && !*menu.pWaitingForKey && !*menu.pEditingField;
}

static void KeyEvent_Hook(SafetyHookContext& ctx)
{
    const auto nKey = ctx.eax;
    if (!IsBackKey(nKey))
        return;

    const auto bDown = *reinterpret_cast<int32_t*>(ctx.esp + 4) != 0;
    if (bDown)
        aSentAsEscape[nKey] = IsMenuTakingBack();

    if (aSentAsEscape[nKey])
        ctx.eax = nKeyEscape;

    if (!bDown)
        aSentAsEscape[nKey] = false;
}

template<class T>
static T Operand(const char* szPattern, ptrdiff_t nOffset)
{
    auto pattern = hook::pattern(szPattern);
    return pattern.empty() ? nullptr : *pattern.get_first<T>(nOffset);
}

static SafetyHookMid KeyEventHook{};

class MenuBack
{
public:
    MenuBack()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto keyEvent = hook::pattern(szKeyEventPattern);
            menu.pKeyCatchers = Operand<const int32_t*>(szKeyCatchersPattern, 2);
            menu.pWaitingForKey = Operand<const int32_t*>(szWaitingForKeyPattern, 13);
            menu.pEditingField = Operand<const int32_t*>(szEditingFieldPattern, 2);

            const auto bFound = menu.pKeyCatchers && menu.pWaitingForKey && menu.pEditingField;
            if (keyEvent.empty() || !bFound)
                return LogWarn("MenuBack: CL_KeyEvent not found, right click and Backspace stay as they are");

            KeyEventHook = safetyhook::create_mid(keyEvent.get_first(), KeyEvent_Hook);
        };
    }
} MenuBack;
