module;

#include <common.hxx>
#include <SDL3/SDL.h>
#include <atomic>
#include <bit>
#include <optional>
#include <string>
#include <string_view>

export module controller;

import aimassist;
import common;
import engine;
import logging;
import settings;

// The PC release kept the Xbox 360 commands (+stance, +usereload, +melee_breath, +breath_binoculars)
// but lost the pad itself. SDL reads the pad on its own thread; the main thread turns it into those
// commands, analog move and look in the usercmd, and menu keys through the engine's event queue.

// IN_Frame, once per main loop iteration.
static constexpr auto szInFramePattern = "68 ? ? ? ? E8 ? ? ? ? 83 C4 04 85 C0 74 36 8A 48 06 84 C9 75 05";

// Sys_QueEvent: time in EAX, then type, value, value2, ptr length and ptr on the stack.
static constexpr auto szQueEventPattern = "8B 0D ? ? ? ? 8B 15 ? ? ? ? 56 57 8B F8 8B C1 25 FF 00 00 00";

// CL_MouseEvent, dx in EAX and dy in EDX. IN_MouseMove calls it only when the mouse really moved.
static constexpr auto szMouseEventPattern = "F6 05 ? ? ? ? 08 74 05 E9 ? ? ? ? 8B 0D ? ? ? ? 53 8A 59 08";

// CL_CreateCmd just after CL_MouseMove, usercmd in EDI. The FLD reads the view pitch.
static constexpr auto szCreateCmdPattern = "8B FE E8 ? ? ? ? D9 05 ? ? ? ? D8 64 24 10";
static constexpr ptrdiff_t nCreateCmdHook = 7;
static constexpr ptrdiff_t nViewAnglesOperand = 9;

// SCR_DrawScreenField reads the client state, then the key catchers.
static constexpr auto szClientStatePattern = "A1 ? ? ? ? 83 F8 05 75 18 6A 00 6A 00 68";
static constexpr auto szKeyCatchersPattern = "F6 05 ? ? ? ? 08 74 0E 83 3D ? ? ? ? 01 74 05";

// CG_EntityEvent, event id in EAX and the centity in ECX; its debug print indexes the event names.
static constexpr auto szEntityEventPattern = "83 EC 4C 53 55 56 57 8B F8 85 FF 8B D9 75 25";
static constexpr auto szEventNamesPattern = "8B 14 BD ? ? ? ? 52 68 ? ? ? ? E8 ? ? ? ? 8A 44 24 1F";

// G_Spawn's load of level.gentities.
static constexpr auto szEntitiesPattern = "8B 0D ? ? ? ? 8B F0 69 F6 FC 01 00 00 03 F1";

// UI_Refresh after Menu_PaintAll: the display in the push, the menu type in the load, then the cursor draw.
static constexpr auto szUiRefreshPattern = "68 ? ? ? ? E8 ? ? ? ? A1 ? ? ? ? 83 C4 04 83 F8 0D 74 43";
static constexpr ptrdiff_t nUiDisplayOperand = 1;
static constexpr ptrdiff_t nMenuTypeOperand = 11;
static constexpr ptrdiff_t nCursorDraw = 0x17;
static constexpr ptrdiff_t nCursorDrawEnd = 0x5A;

// UI_MouseEvent, dx in EAX and dy in EDX; it reruns the hover under the cursor.
static constexpr auto szUiMouseEventPattern = "8B 0D ? ? ? ? 03 C8 89 0D ? ? ? ? 79 04 33 C9 EB 0D";

// Menu_HandleMouseMove. The arrows call it after moving focus, and it drops any focus the cursor is not over.
static constexpr auto szMenuMouseMovePattern = "55 8B EC 83 E4 F8 83 EC 14 53 56 33 C0 57 8B 7D 0C 3B F8";

// Item_RunScript(display, item, script).
static constexpr auto szItemRunScriptPattern =
    "81 EC 08 08 00 00 53 55 56 57 33 C0 B9 00 01 00 00 8D BC 24 18 04 00 00 F3 AB 8B 84 24 20 08 00 00";

// UI display: the stack of open menus.
static constexpr ptrdiff_t nDisplayMenus = 0x130;
static constexpr ptrdiff_t nDisplayMenuCount = 0x170;

// Menus and items share the window flags.
static constexpr ptrdiff_t nWindowFlags = 0xE8;
static constexpr uint32_t nWindowMouseOver = 1;
static constexpr uint32_t nWindowFocus = 2;
static constexpr uint32_t nWindowVisible = 4;

// menuDef_t
static constexpr ptrdiff_t nMenuItemCount = 0x218;
static constexpr ptrdiff_t nMenuCursorItem = 0x220;
static constexpr ptrdiff_t nMenuItems = 0x27C;

// itemDef_t
static constexpr ptrdiff_t nItemMouseEnter = 0x2A8;
static constexpr ptrdiff_t nItemMouseExit = 0x2AC;

// UI_SetActiveMenu's pregame, the Click to Start screen. CL_KeyEvent lets only a left click through to it.
static constexpr int32_t nMenuPregame = 6;

// usercmd_t forwardmove and rightmove, signed bytes.
static constexpr ptrdiff_t nCmdForward = 0x18;
static constexpr ptrdiff_t nCmdRight = 0x19;

// gentity_t health, from the "give" field table; the player is entity 0.
static constexpr ptrdiff_t nEntityHealth = 0x13C;

// centity_t entity number, inside its entityState.
static constexpr ptrdiff_t nCentNumber = 0xA8;

static constexpr int32_t nStateCinematic = 1;
static constexpr int32_t nStateLoading = 2;
static constexpr int32_t nStateActive = 4;
static constexpr int32_t nCatcherConsole = 1;
static constexpr int32_t nCatcherUi = 8;

static constexpr int32_t nEventKey = 1;

static constexpr int32_t nKeyEnter = 13;
static constexpr int32_t nKeyEscape = 27;
static constexpr int32_t nKeyUpArrow = 154;
static constexpr int32_t nKeyDownArrow = 155;
static constexpr int32_t nKeyLeftArrow = 156;
static constexpr int32_t nKeyRightArrow = 157;
static constexpr int32_t nKeyMouse1 = 200;

// gpad_stick_deadzone_min and max, gpad_button_deadzone, gpad_stick_pressed and gpad_menu_scroll_delay as
// the xex registers them (0x822CC1B0).
static constexpr float fStickDeadzone = 0.25f;
static constexpr float fStickDeadzoneMax = 0.01f;
static constexpr float fTriggerDeadzone = 0.13f;
static constexpr float fStickPressed = 0.4f;
static constexpr uint64_t nMenuRepeatMilliseconds = 210;

// g_useholdtime as the xex registers it: a tap of X reloads, a hold picks up. The PC registers 0.
static constexpr int32_t nUseHoldMilliseconds = 250;

static constexpr float fVibrationScale = 1.5f;
static constexpr float fAdsLookScale = 0.6f;
static constexpr float fPitchLookScale = 0.7f;

export enum Button
{
    BTN_A, BTN_B, BTN_X, BTN_Y,
    BTN_LB, BTN_RB, BTN_LT, BTN_RT,
    BTN_BACK, BTN_START, BTN_LS, BTN_RS,
    BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
    BTN_COUNT,
};

// The triggers are axes, read apart.
static constexpr SDL_GamepadButton aSdlButtons[BTN_COUNT] =
{
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_BUTTON_INVALID,
    SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
};

struct Action
{
    int32_t nButton;
    const char* szCommand;
};

// The Xbox 360 sheet. B is +stance: a tap crouches, held for cl_stanceHoldTime it goes prone.
// X is +usereload, which uses when there is something to use and reloads otherwise.
static constexpr Action aActions[] =
{
    { BTN_RT,    "+attack"           },
    { BTN_LT,    "+speed"            },
    { BTN_RB,    "+frag"             },
    { BTN_LB,    "+smoke"            },
    { BTN_A,     "+gostand"          },
    { BTN_B,     "+stance"           },
    { BTN_X,     "+usereload"        },
    { BTN_Y,     "weapnext"          },
    { BTN_RS,    "+melee_breath"     },
    { BTN_LS,    "+breath_binoculars"},
    { BTN_BACK,  "+scores"           },
    { BTN_LEFT,  "+leanleft"         },
    { BTN_RIGHT, "+leanright"        },
};

// Commands the hints ask about that sit on a button under another name.
static constexpr std::pair<std::string_view, int32_t> aOtherCommands[] =
{
    { "+activate",    BTN_X },
    { "+reload",      BTN_X },
    { "+melee",       BTN_RS },
    { "+holdbreath",  BTN_LS },
    { "+binoculars",  BTN_LS },
    { "+prone",       BTN_B },
    { "goprone",      BTN_B },
    { "gocrouch",     BTN_B },
    { "togglecrouch", BTN_B },
    { "toggleprone",  BTN_B },
    { "lowerstance",  BTN_B },
    { "raisestance",  BTN_A },
    { "+moveup",      BTN_A },
    { "toggleads",    BTN_LT },
};

struct PadState
{
    uint16_t nButtons;
    float fLeftX;
    float fLeftY;
    float fRightX;
    float fRightY;
    bool bConnected;
};

struct EngineState
{
    int32_t* pClientState;
    int32_t* pKeyCatchers;
    float* pViewAngles;
    uint8_t** ppEntities;
    void* pQueEvent;
    uint8_t* pUiDisplay;
    int32_t* pMenuType;
    void* pUiMouseEvent;
    void(__cdecl* ItemRunScript)(uint8_t* pDisplay, uint8_t* pItem, const char* szScript);
};

static EngineState game{};

static std::mutex mutexPad;
static PadState padShared{};

static std::atomic<int32_t> nStickLayout = 0;
static std::atomic<float> fSensitivity = 5.0f;
static std::atomic<bool> bInvertX = false;
static std::atomic<bool> bInvertY = false;
static std::atomic<int32_t> nVibration = 100;

// Last device touched; keyboard and mouse clear it.
static std::atomic<bool> bPadActive = false;

export bool IsPadActive()
{
    return bPadActive;
}

// Main thread only, set by IN_Frame and read by the usercmd hook.
static float fMoveForward = 0.0f;
static float fMoveRight = 0.0f;
static float fLookX = 0.0f;
static float fLookY = 0.0f;
static bool bAdsHeld = false;
static bool bPadInGame = false;

static std::atomic<uint64_t> nRumbleUntil = 0;

// First pad plugged in plays until unplugged. Only the pad thread opens and closes it.
static std::atomic<SDL_Gamepad*> pPad = nullptr;

static void SetVibration(float fLeft, float fRight)
{
    auto* pRumblePad = pPad.load();
    if (!pRumblePad)
        return;

    const auto fStrength = fVibrationScale * nVibration / 100.0f;
    const auto Motor = [fStrength](float f)
    {
        return static_cast<Uint16>(std::clamp(f * fStrength, 0.0f, 1.0f) * 65535.0f);
    };

    // Duration 0 holds the motors until the next call.
    SDL_RumbleGamepad(pRumblePad, Motor(fLeft), Motor(fRight), 0);
}

static int32_t PlayerHealth()
{
    auto* pEntities = game.ppEntities ? *game.ppEntities : nullptr;
    return pEntities ? *reinterpret_cast<int32_t*>(pEntities + nEntityHealth) : 0;
}

static void Rumble(float fLeft, float fRight, uint32_t nMilliseconds)
{
    if (!nVibration || !bPadActive || PlayerHealth() <= 0)
        return;

    nRumbleUntil = GetTickCount64() + nMilliseconds;
    SetVibration(fLeft, fRight);
}

static void StopRumble()
{
    nRumbleUntil = 0;
    SetVibration(0.0f, 0.0f);
}

// Deadzone on the stick's distance from centre, so diagonals keep their speed.
static void Stick(Sint16 nRawX, Sint16 nRawY, float& fOutX, float& fOutY)
{
    const auto fX = std::clamp(nRawX / 32767.0f, -1.0f, 1.0f);
    const auto fY = std::clamp(nRawY / 32767.0f, -1.0f, 1.0f);
    const auto fMagnitude = std::sqrt(fX * fX + fY * fY);

    if (fMagnitude <= fStickDeadzone)
    {
        fOutX = fOutY = 0.0f;
        return;
    }

    const auto fRange = 1.0f - fStickDeadzone - fStickDeadzoneMax;
    const auto fScaled = (std::min)((fMagnitude - fStickDeadzone) / fRange, 1.0f);
    fOutX = fX / fMagnitude * fScaled;
    fOutY = fY / fMagnitude * fScaled;
}

static void OpenFirstPad()
{
    int nCount = 0;
    auto* pIds = SDL_GetGamepads(&nCount);
    if (!pIds)
        return;

    if (nCount > 0)
    {
        auto* pOpened = SDL_OpenGamepad(pIds[0]);
        const auto* szName = pOpened ? SDL_GetGamepadName(pOpened) : SDL_GetError();
        LogInfo("Controller: {} {}", pOpened ? "plugged in" : "failed to open", szName ? szName : "");
        pPad = pOpened;
    }

    SDL_free(pIds);
}

static void UpdatePad()
{
    static bool bRescan = true;

    SDL_PumpEvents();

    SDL_Event event{};
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1)
    {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED)
            bRescan = true;
    }

    if (!bRescan)
        return;

    bRescan = false;

    auto* pOld = pPad.load();
    if (pOld && SDL_GamepadConnected(pOld))
        return;

    if (pOld)
    {
        pPad = nullptr;
        SDL_CloseGamepad(pOld);
        LogInfo("Controller: unplugged");
    }

    OpenFirstPad();
}

// SDL's sticks point y down. Not plain negation, -32768 has no positive.
static Sint16 StickUp(Sint16 nRaw)
{
    return static_cast<Sint16>(-1 - nRaw);
}

static bool TriggerHeld(SDL_Gamepad* pReadPad, SDL_GamepadAxis eAxis)
{
    return SDL_GetGamepadAxis(pReadPad, eAxis) / 32767.0f > fTriggerDeadzone;
}

static PadState ReadPad()
{
    PadState state{};
    UpdatePad();

    auto* pReadPad = pPad.load();
    if (!pReadPad)
        return state;

    state.bConnected = true;

    const auto nLeftX = SDL_GetGamepadAxis(pReadPad, SDL_GAMEPAD_AXIS_LEFTX);
    const auto nLeftY = StickUp(SDL_GetGamepadAxis(pReadPad, SDL_GAMEPAD_AXIS_LEFTY));
    const auto nRightX = SDL_GetGamepadAxis(pReadPad, SDL_GAMEPAD_AXIS_RIGHTX);
    const auto nRightY = StickUp(SDL_GetGamepadAxis(pReadPad, SDL_GAMEPAD_AXIS_RIGHTY));
    Stick(nLeftX, nLeftY, state.fLeftX, state.fLeftY);
    Stick(nRightX, nRightY, state.fRightX, state.fRightY);

    for (int32_t i = 0; i < BTN_COUNT; i++)
    {
        const auto eButton = aSdlButtons[i];
        if (eButton != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(pReadPad, eButton))
            state.nButtons |= 1 << i;
    }

    if (TriggerHeld(pReadPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER))
        state.nButtons |= 1 << BTN_LT;
    if (TriggerHeld(pReadPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER))
        state.nButtons |= 1 << BTN_RT;

    return state;
}

static bool AnyInput(const PadState& state)
{
    return state.nButtons || state.fLeftX || state.fLeftY || state.fRightX || state.fRightY;
}

// Polling stays off the frame thread.
static void PadThread()
{
    for (;;)
    {
        Sleep(8);

        const auto state = ReadPad();
        if (AnyInput(state))
            bPadActive = true;

        {
            std::scoped_lock lock(mutexPad);
            padShared = state;
        }

        const auto nUntil = nRumbleUntil.load();
        if (nUntil && GetTickCount64() >= nUntil)
            StopRumble();
    }
}

static void StartPadThread()
{
    // SDL's own backends stay on, WGI alone misses pads under Proton and before Windows 10.
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");

    if (!SDL_Init(SDL_INIT_GAMEPAD))
        return LogWarn("Controller: SDL failed to start: {}", SDL_GetError());

    std::thread(PadThread).detach();
}

// Main thread only, like the window procedure.
static bool bQueueingOwnKey = false;

static void QueueKey(int32_t nKey, int32_t nDown)
{
    auto* pFunction = game.pQueEvent;
    const auto nType = nEventKey;
    bQueueingOwnKey = true;
    __asm
    {
        push 0
        push 0
        push nDown
        push nKey
        push nType
        xor eax, eax
        call pFunction
        add esp, 0x14
    }
    bQueueingOwnKey = false;
}

static void Tap(int32_t nKey)
{
    QueueKey(nKey, 1);
    QueueKey(nKey, 0);
}

static void Exec(std::string_view command)
{
    AddCommand((std::string(command) + "\n").c_str());
}

// "+attack" lets go with "-attack"; plain commands have nothing to let go.
static void Release(std::string_view command)
{
    if (command.starts_with('+'))
        Exec("-" + std::string(command.substr(1)));
}

// The button a command sits on, for prompts.
export std::optional<int32_t> PadButtonFor(std::string_view command)
{
    for (const auto& action : aActions)
    {
        if (command == action.szCommand)
            return action.nButton;
    }

    for (const auto& [name, nButton] : aOtherCommands)
    {
        if (command == name)
            return nButton;
    }

    return std::nullopt;
}

static uint16_t nHeldGameButtons = 0;

// Held out of a menu, ignored until let go, so the Start that closes the pause menu does not reopen it.
static uint16_t nStaleButtons = 0;
static uint16_t nHeldMenuButtons = 0;
static uint64_t aMenuRepeatAt[BTN_COUNT]{};

// Whatever is held lets go on the way into a menu, or the game keeps firing behind it.
static void ReleaseGameButtons()
{
    for (const auto& action : aActions)
    {
        if (nHeldGameButtons & (1 << action.nButton))
            Release(action.szCommand);
    }

    nHeldGameButtons = 0;
    bAdsHeld = false;
    fMoveForward = fMoveRight = fLookX = fLookY = 0.0f;
    StopRumble();
}

// Southpaw swaps the sticks.
struct Sticks
{
    float fMoveX;
    float fMoveY;
    float fLookX;
    float fLookY;
};

static Sticks SplitSticks(const PadState& state)
{
    const auto bSouthpaw = nStickLayout == 1;

    Sticks sticks{};
    sticks.fMoveX = bSouthpaw ? state.fRightX : state.fLeftX;
    sticks.fMoveY = bSouthpaw ? state.fRightY : state.fLeftY;
    sticks.fLookX = bSouthpaw ? state.fLeftX : state.fRightX;
    sticks.fLookY = bSouthpaw ? state.fLeftY : state.fRightY;
    return sticks;
}

static void TickGame(const PadState& state)
{
    nStaleButtons &= state.nButtons;
    const auto nButtons = static_cast<uint16_t>(state.nButtons & ~nStaleButtons);
    const auto nPressed = static_cast<uint16_t>(nButtons & ~nHeldGameButtons);
    const auto nReleased = static_cast<uint16_t>(nHeldGameButtons & ~nButtons);

    for (const auto& action : aActions)
    {
        if (nPressed & (1 << action.nButton))
            Exec(action.szCommand);
        else if (nReleased & (1 << action.nButton))
            Release(action.szCommand);
    }

    if (nPressed & (1 << BTN_START))
        Tap(nKeyEscape);

    const auto sticks = SplitSticks(state);
    fMoveRight = sticks.fMoveX;
    fMoveForward = sticks.fMoveY;
    fLookX = sticks.fLookX;
    fLookY = sticks.fLookY;

    bAdsHeld = (nButtons & (1 << BTN_LT)) != 0;
    nHeldGameButtons = nButtons;
}

static uint16_t AddStickNav(const Sticks& sticks, uint16_t nButtons)
{
    if (sticks.fMoveY > fStickPressed)
        nButtons |= 1 << BTN_UP;
    if (sticks.fMoveY < -fStickPressed)
        nButtons |= 1 << BTN_DOWN;
    if (sticks.fMoveX < -fStickPressed)
        nButtons |= 1 << BTN_LEFT;
    if (sticks.fMoveX > fStickPressed)
        nButtons |= 1 << BTN_RIGHT;
    return nButtons;
}

// A held direction steps, then repeats every gpad_menu_scroll_delay.
static void UpdateNav(uint16_t nButtons, int32_t nButton, int32_t nKey, uint64_t nNow)
{
    if (!(nButtons & (1 << nButton)))
        return;

    const auto bFirst = !(nHeldMenuButtons & (1 << nButton));
    if (!bFirst && nNow < aMenuRepeatAt[nButton])
        return;

    aMenuRepeatAt[nButton] = nNow + nMenuRepeatMilliseconds;
    Tap(nKey);
}

static uint32_t& WindowFlags(uint8_t* pWindow)
{
    return *reinterpret_cast<uint32_t*>(pWindow + nWindowFlags);
}

static bool IsFocused(uint8_t* pWindow)
{
    constexpr auto nWanted = nWindowFocus | nWindowVisible;
    return (WindowFlags(pWindow) & nWanted) == nWanted;
}

// Menu_GetFocused: the topmost open menu holding focus.
static uint8_t* FocusedMenu()
{
    const auto nCount = *reinterpret_cast<int32_t*>(game.pUiDisplay + nDisplayMenuCount);
    auto** ppMenus = reinterpret_cast<uint8_t**>(game.pUiDisplay + nDisplayMenus);

    for (auto i = nCount - 1; i >= 0; i--)
    {
        if (IsFocused(ppMenus[i]))
            return ppMenus[i];
    }

    return nullptr;
}

static uint8_t* FocusedItem(uint8_t* pMenu)
{
    const auto nCount = *reinterpret_cast<int32_t*>(pMenu + nMenuItemCount);
    auto** ppItems = *reinterpret_cast<uint8_t***>(pMenu + nMenuItems);

    for (int32_t i = 0; i < nCount; i++)
    {
        if (IsFocused(ppItems[i]))
            return ppItems[i];
    }

    return nullptr;
}

static void RunItemScript(uint8_t* pItem, ptrdiff_t nScript)
{
    game.ItemRunScript(game.pUiDisplay, pItem, *reinterpret_cast<const char**>(pItem + nScript));
}

static uint8_t* pHoverMenu = nullptr;
static uint8_t* pHoverItem = nullptr;

// Pad focus runs the mouse hover scripts, so the hover sound and colour come with it.
static void UpdatePadHover(uint8_t* pMenu)
{
    auto* pItem = FocusedItem(pMenu);
    if (pItem == pHoverItem)
        return;

    if (pHoverItem && pHoverMenu == pMenu && (WindowFlags(pHoverItem) & nWindowMouseOver))
    {
        RunItemScript(pHoverItem, nItemMouseExit);
        WindowFlags(pHoverItem) &= ~nWindowMouseOver;
    }

    pHoverMenu = pMenu;
    pHoverItem = pItem;
    if (pItem && !(WindowFlags(pItem) & nWindowMouseOver))
    {
        RunItemScript(pItem, nItemMouseEnter);
        WindowFlags(pItem) |= nWindowMouseOver;
    }
}

static uint8_t* pSeenMenu = nullptr;

// A menu starts highlighted once the pad is in use. The menu's own arrows pick the first item, or step
// off the last one used and back. True when it acted, so the press that woke it does nothing else.
static bool UpdateMenuFocus()
{
    if (!bPadActive)
    {
        pSeenMenu = nullptr;
        pHoverItem = nullptr;
        return false;
    }

    auto* pMenu = FocusedMenu();
    if (pMenu)
        UpdatePadHover(pMenu);

    if (pMenu == pSeenMenu)
        return false;

    pSeenMenu = pMenu;
    if (!pMenu || FocusedItem(pMenu))
        return false;

    Tap(nKeyDownArrow);
    if (*reinterpret_cast<int32_t*>(pMenu + nMenuCursorItem) >= 0)
        Tap(nKeyUpArrow);
    return true;
}

static bool bPadHover = false;

// The pregame takes a click only: the hover is rerun under the hidden cursor, which its button covers.
static void ClickPregame()
{
    auto* pFunction = game.pUiMouseEvent;
    bPadHover = true;
    __asm
    {
        xor eax, eax
        xor edx, edx
        call pFunction
    }
    bPadHover = false;
    Tap(nKeyMouse1);
}

static bool TickPregame(uint16_t nPressed)
{
    if (*game.pMenuType != nMenuPregame)
        return false;

    if (nPressed & ((1 << BTN_A) | (1 << BTN_START)))
        ClickPregame();
    return true;
}

// The menus take the keyboard's own keys, so nothing in them has to change.
static void TickMenu(const PadState& state, uint64_t nNow)
{
    const auto nButtons = AddStickNav(SplitSticks(state), state.nButtons);
    const auto nPressed = static_cast<uint16_t>(nButtons & ~nHeldMenuButtons);

    if (game.pUiDisplay)
    {
        if (TickPregame(nPressed))
        {
            nHeldMenuButtons = nButtons;
            return;
        }

        if (UpdateMenuFocus())
        {
            nHeldMenuButtons = nButtons;
            return;
        }
    }

    UpdateNav(nButtons, BTN_UP, nKeyUpArrow, nNow);
    UpdateNav(nButtons, BTN_DOWN, nKeyDownArrow, nNow);
    UpdateNav(nButtons, BTN_LEFT, nKeyLeftArrow, nNow);
    UpdateNav(nButtons, BTN_RIGHT, nKeyRightArrow, nNow);

    if (nPressed & (1 << BTN_A))
        Tap(nKeyEnter);
    if (nPressed & ((1 << BTN_B) | (1 << BTN_START)))
        Tap(nKeyEscape);

    nHeldMenuButtons = nButtons;
}

// CL_KeyEvent turns any key below 0x80 into the skip during a video or a load prompt.
static void TickSkip(const PadState& state)
{
    constexpr uint16_t nSkipButtons = (1 << BTN_A) | (1 << BTN_START);
    const auto nPressed = static_cast<uint16_t>(state.nButtons & ~nHeldMenuButtons);

    if (nPressed & nSkipButtons)
        Tap(nKeyEnter);

    nHeldMenuButtons = state.nButtons;
}

// Rumble on damage follows the player's health, so falls and explosions count as well as bullets.
static void UpdateDamageRumble()
{
    static int32_t nLastHealth = 0;
    const auto nHealth = PlayerHealth();

    if (nHealth > 0 && nHealth < nLastHealth)
    {
        const auto fAmount = std::clamp((nLastHealth - nHealth) / 50.0f, 0.35f, 1.0f);
        Rumble(fAmount, fAmount * 0.6f, 250);
    }

    nLastHealth = nHealth;
}

static void UpdateUseHold()
{
    if (auto* pUseHold = FindDvar("g_useholdtime"))
        pUseHold->nValue = bPadActive ? nUseHoldMilliseconds : 0;
}

static SafetyHookInline InFrameHook{};

static void __cdecl InFrame_Hook()
{
    InFrameHook.ccall();

    PadState state{};
    {
        std::scoped_lock lock(mutexPad);
        state = padShared;
    }

    bPadInGame = false;
    UpdateUseHold();

    const auto bBlocked = GameInputBlocked().load();
    if (bBlocked || !state.bConnected)
    {
        if (nHeldGameButtons)
            ReleaseGameButtons();

        nHeldMenuButtons = state.nButtons;
        nStaleButtons = state.nButtons;
        return;
    }

    UpdateDamageRumble();

    const auto nState = *game.pClientState;
    const auto bMenu = (*game.pKeyCatchers & (nCatcherConsole | nCatcherUi)) != 0;

    if (!bMenu)
    {
        pSeenMenu = nullptr;
        pHoverItem = nullptr;
    }

    if (bMenu || nState != nStateActive)
    {
        if (nHeldGameButtons)
            ReleaseGameButtons();

        nStaleButtons = state.nButtons;

        if (bMenu)
            TickMenu(state, GetTickCount64());
        else if (nState == nStateCinematic || nState == nStateLoading)
            TickSkip(state);
        return;
    }

    TickGame(state);
    nHeldMenuButtons = state.nButtons;
    bPadInGame = true;
}

// The stick adds to the keyboard's move, clamped to a signed byte like the engine's own.
static void AddMove(uint8_t* pCmd, ptrdiff_t nOffset, float fValue)
{
    auto* pMove = reinterpret_cast<int8_t*>(pCmd + nOffset);
    const auto nTotal = static_cast<int32_t>(*pMove) + static_cast<int32_t>(fValue * 127.0f);
    *pMove = static_cast<int8_t>(std::clamp(nTotal, -127, 127));
}

static float FrameSeconds()
{
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);

    auto fSeconds = 0.0f;
    if (last.QuadPart != 0)
        fSeconds = static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(frequency.QuadPart);

    last = now;
    return std::clamp(fSeconds, 0.0f, 0.1f);
}

// cl_yawspeed and cl_pitchspeed are the keyboard turn rates, 140 degrees a second.
static float TurnRate(const char* szName)
{
    const auto* pDvar = FindDvar(szName);
    return pDvar ? pDvar->fValue : 140.0f;
}

// The xex's CL_GamepadMove stretches the stick's circle to the keyboard's square, so a full diagonal
// gives both axes in full like two keys do. Without it the engine's diagonal runs at 0.707.
static float SquareScale(float fX, float fY)
{
    const auto fMajor = (std::max)(std::abs(fX), std::abs(fY));
    if (fMajor == 0.0f)
        return 1.0f;

    const auto fRatio = (std::min)(std::abs(fX), std::abs(fY)) / fMajor;
    return std::sqrt(1.0f + fRatio * fRatio);
}

static void ApplyStickLook(float fDelta)
{
    // A curve on the stick's distance from centre keeps small moves fine and the edge fast;
    // the 0.1 to 20 slider lands on the console's range at its middle.
    const auto fScale = 0.1875f * (fSensitivity.load() - 1.0f) + 0.5f;
    const auto fAdsScale = bAdsHeld ? fAdsLookScale : 1.0f;
    const auto fLook = (std::min)(std::sqrt(fLookX * fLookX + fLookY * fLookY), 1.0f);
    const auto fCurve = fLook * fLook * fScale * fAdsScale * SquareScale(fLookX, fLookY);

    const auto assist = AimAssistFrame({ fDelta, fLookX, bAdsHeld });
    const auto fYaw = fLookX * fCurve * assist.fYawScale * (bInvertX ? -1.0f : 1.0f);
    const auto fPitch = fLookY * fCurve * fPitchLookScale * assist.fPitchScale * (bInvertY ? -1.0f : 1.0f);

    game.pViewAngles[1] += assist.fYawAdd - TurnRate("cl_yawspeed") * fDelta * fYaw;
    game.pViewAngles[0] += assist.fPitchAdd - TurnRate("cl_pitchspeed") * fDelta * fPitch;
}

// Runs after the keyboard and mouse moves are in, ahead of the pitch clamp and CL_FinishMove.
// Aim assist turns the view with the sticks at rest too, so it runs while the pad is the last device used.
static void CreateCmd_Hook(SafetyHookContext& ctx)
{
    const auto fDelta = FrameSeconds();
    if (!bPadInGame || !bPadActive)
        return;

    auto* pCmd = reinterpret_cast<uint8_t*>(ctx.edi);
    const auto fSquare = SquareScale(fMoveRight, fMoveForward);
    AddMove(pCmd, nCmdForward, fMoveForward * fSquare);
    AddMove(pCmd, nCmdRight, fMoveRight * fSquare);
    ApplyStickLook(fDelta);
}

enum class EventKind : uint8_t
{
    None,
    Fire,
    Melee,
};

static constexpr size_t nMaxEvents = 256;
static std::array<EventKind, nMaxEvents> aEventKinds{};

static constexpr std::string_view aFireEvents[] =
{
    "EV_FIRE_WEAPON", "EV_FIRE_WEAPONB", "EV_FIRE_WEAPON_LASTSHOT", "EV_FIRE_WEAPON_MG42",
    "EV_FIRE_QUADBARREL_1", "EV_FIRE_QUADBARREL_2",
};

static bool InExe(const void* p)
{
    const auto nBase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(nBase);
    const auto* pNt = reinterpret_cast<const IMAGE_NT_HEADERS*>(nBase + pDos->e_lfanew);
    const auto n = reinterpret_cast<uintptr_t>(p);
    return n >= nBase && n < nBase + pNt->OptionalHeader.SizeOfImage;
}

// Event numbers come from the game's own name table, which ends where the names stop starting "EV_".
static void ReadEventKinds(const char* const* ppNames)
{
    for (size_t i = 0; i < nMaxEvents && InExe(ppNames + i) && InExe(ppNames[i]); i++)
    {
        const std::string_view name(ppNames[i]);
        if (!name.starts_with("EV_"))
            break;

        if (std::ranges::find(aFireEvents, name) != std::end(aFireEvents))
            aEventKinds[i] = EventKind::Fire;
        else if (name == "EV_MELEE_HIT")
            aEventKinds[i] = EventKind::Melee;
    }
}

static uint64_t nNextEventRumble = 0;

// Only shots and hits the game really performs reach here, the player's predicted ones included.
static void EntityEvent_Hook(SafetyHookContext& ctx)
{
    const auto nEvent = static_cast<size_t>(ctx.eax);
    if (nEvent >= nMaxEvents || !ctx.ecx)
        return;

    const auto nEntity = *reinterpret_cast<uint16_t*>(ctx.ecx + nCentNumber);
    const auto nNow = GetTickCount64();
    if (nEntity != 0 || nNow < nNextEventRumble)
        return;

    if (aEventKinds[nEvent] == EventKind::Fire)
    {
        nNextEventRumble = nNow + 45;
        Rumble(0.30f, 0.55f, 70);
    }
    else if (aEventKinds[nEvent] == EventKind::Melee)
    {
        nNextEventRumble = nNow + 150;
        Rumble(0.55f, 0.55f, 150);
    }
}

template<class T>
static T Operand(const char* szPattern, ptrdiff_t nOffset)
{
    auto pattern = hook::pattern(szPattern);
    return pattern.empty() ? nullptr : *pattern.get_first<T>(nOffset);
}

static bool FindEngine()
{
    game.pClientState = Operand<int32_t*>(szClientStatePattern, 1);
    game.pKeyCatchers = Operand<int32_t*>(szKeyCatchersPattern, 2);
    game.ppEntities = Operand<uint8_t**>(szEntitiesPattern, 2);

    auto queEvent = hook::pattern(szQueEventPattern);
    game.pQueEvent = queEvent.empty() ? nullptr : queEvent.get_first();

    const auto bFound = game.pClientState && game.pKeyCatchers && game.ppEntities && game.pQueEvent;
    return bFound && CanAddCommand();
}

static SafetyHookMid CreateCmdHook{};
static SafetyHookMid EntityEventHook{};
static SafetyHookMid QueEventHook{};
static SafetyHookMid MouseEventHook{};

// Only real keyboard and mouse input hands prompts back. Windows counts pad input as user input too,
// so GetLastInputInfo cannot tell the two apart.
static void QueEvent_Hook(SafetyHookContext& ctx)
{
    const auto nType = *reinterpret_cast<int32_t*>(ctx.esp + 4);
    if (nType == nEventKey && !bQueueingOwnKey)
        bPadActive = false;
}

static void MouseEvent_Hook(SafetyHookContext&)
{
    bPadActive = false;
}

static void HookKeyboardAndMouse()
{
    QueEventHook = safetyhook::create_mid(game.pQueEvent, QueEvent_Hook);

    auto mouseEvent = hook::pattern(szMouseEventPattern);
    if (mouseEvent.empty())
        return LogWarn("Controller: CL_MouseEvent not found, only keys hand prompts back");

    MouseEventHook = safetyhook::create_mid(mouseEvent.get_first(), MouseEvent_Hook);
}

static void HookRumbleEvents()
{
    auto entityEvent = hook::pattern(szEntityEventPattern);
    const auto* ppNames = Operand<const char* const*>(szEventNamesPattern, 3);
    if (entityEvent.empty() || !ppNames)
        return LogWarn("Controller: CG_EntityEvent not found, no rumble on firing");

    ReadEventKinds(ppNames);
    EntityEventHook = safetyhook::create_mid(entityEvent.get_first(), EntityEvent_Hook);
}

static SafetyHookMid CursorDrawHook{};
static uintptr_t nCursorDrawEndAddress = 0;

// The cursor hides while the pad is the last device used, and shows again when the mouse moves.
static void CursorDraw_Hook(SafetyHookContext& ctx)
{
    if (bPadActive)
        ctx.eip = nCursorDrawEndAddress;
}

static SafetyHookInline MenuMouseMoveHook{};

// The hidden cursor has no say while the pad is in use, so focus from the arrows stays put.
static int32_t __cdecl MenuMouseMove_Hook(void* pDisplay, uint8_t* pMenu, float fX, float fY)
{
    if (bPadActive && !bPadHover)
        return 0;

    return MenuMouseMoveHook.ccall<int32_t>(pDisplay, pMenu, fX, fY);
}

static void HookMenus()
{
    auto uiRefresh = hook::pattern(szUiRefreshPattern);
    auto uiMouseEvent = hook::pattern(szUiMouseEventPattern);
    auto menuMouseMove = hook::pattern(szMenuMouseMovePattern);
    auto itemRunScript = hook::pattern(szItemRunScriptPattern);
    if (uiRefresh.empty() || uiMouseEvent.empty() || menuMouseMove.empty() || itemRunScript.empty())
        return LogWarn("Controller: UI_Refresh not found, menus keep the cursor and start unhighlighted");

    game.pUiDisplay = *uiRefresh.get_first<uint8_t*>(nUiDisplayOperand);
    game.pMenuType = *uiRefresh.get_first<int32_t*>(nMenuTypeOperand);
    game.pUiMouseEvent = uiMouseEvent.get_first();
    game.ItemRunScript = reinterpret_cast<decltype(game.ItemRunScript)>(itemRunScript.get_first());

    nCursorDrawEndAddress = reinterpret_cast<uintptr_t>(uiRefresh.get_first(nCursorDrawEnd));
    CursorDrawHook = safetyhook::create_mid(uiRefresh.get_first(nCursorDraw), CursorDraw_Hook);
    MenuMouseMoveHook = safetyhook::create_inline(menuMouseMove.get_first(), MenuMouseMove_Hook);
}

static void InstallHooks()
{
    auto inFrame = hook::pattern(szInFramePattern);
    auto createCmd = hook::pattern(szCreateCmdPattern);
    if (inFrame.empty() || createCmd.empty() || !FindEngine())
        return LogWarn("Controller: engine code not found, no controller");

    game.pViewAngles = *createCmd.get_first<float*>(nViewAnglesOperand);

    StartPadThread();
    InFrameHook = safetyhook::create_inline(inFrame.get_first(), InFrame_Hook);
    CreateCmdHook = safetyhook::create_mid(createCmd.get_first(nCreateCmdHook), CreateCmd_Hook);
    HookKeyboardAndMouse();
    HookRumbleEvents();
    HookMenus();
}

class Controller
{
public:
    Controller()
    {
        // After the engine bridge has found Cbuf_AddText.
        OverlordFix::onInitEvent().add([]()
        {
            BindInt(nStickLayout, PREF_STICKLAYOUT);
            BindFloat(fSensitivity, PREF_LOOKSENSITIVITY);
            BindBool(bInvertX, PREF_INVERTXAXIS);
            BindBool(bInvertY, PREF_INVERTYAXIS);
            BindInt(nVibration, PREF_VIBRATION);
            InstallHooks();
        }, 110);

        OverlordFix::onShutdownEvent() += []()
        {
            StopRumble();
        };
    }
} Controller;
