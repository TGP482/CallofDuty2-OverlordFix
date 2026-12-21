module;

#include <common.hxx>
#include <SDL3/SDL.h>
#include <atomic>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module controller;

import aimassist;
import common;
import engine;
import logging;
import menulimit;
import rumble;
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

// Item_EnableShowViaDvar(item, flag): false for an item its dvarTest hides.
static constexpr auto szItemShownPattern =
    "55 8B EC 83 E4 F8 81 EC 0C 08 00 00 53 56 57 33 C0 B9 00 01 00 00 8D BC 24 18 04 00 00 F3 AB 8B 7D 08 85 FF";
static constexpr int32_t nShowDvarFlag = 1;

// UI display: the stack of open menus.
static constexpr ptrdiff_t nDisplayMenus = 0x130;
static constexpr ptrdiff_t nDisplayMenuCount = 0x170;

// Menus and items share the window name and flags.
static constexpr ptrdiff_t nWindowName = 0xC0;
static constexpr ptrdiff_t nWindowStaticFlags = 0xE4;
static constexpr uint32_t nWindowDecoration = 0x100000;
static constexpr ptrdiff_t nWindowFlags = 0xE8;
static constexpr uint32_t nWindowMouseOver = 1;
static constexpr uint32_t nWindowFocus = 2;
static constexpr uint32_t nWindowVisible = 4;

// menuDef_t
static constexpr ptrdiff_t nMenuItemCount = 0x218;
static constexpr ptrdiff_t nMenuCursorItem = 0x220;
static constexpr ptrdiff_t nMenuItems = 0x27C;

// itemDef_t
static constexpr ptrdiff_t nItemX = 0x00;
static constexpr ptrdiff_t nItemY = 0x04;
static constexpr ptrdiff_t nItemTextWidth = 0x218;
static constexpr ptrdiff_t nItemMouseEnter = 0x2A8;
static constexpr ptrdiff_t nItemMouseExit = 0x2AC;
static constexpr ptrdiff_t nItemAction = 0x2B0;

// UI_SetActiveMenu's pregame, the Click to Start screen. CL_KeyEvent lets only a left click through to it.
static constexpr int32_t nMenuPregame = 6;

// usercmd_t forwardmove and rightmove, signed bytes.
static constexpr ptrdiff_t nCmdForward = 0x18;
static constexpr ptrdiff_t nCmdRight = 0x19;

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

// The motors stop when the game has not set them for this long, as when a level loads.
static constexpr uint64_t nVibrationMilliseconds = 250;

// input_viewSensitivity is 0.8, 1, 1.8 or 4 on the console, so the slider's 5 is its medium and 20 its very high.
static constexpr float fSliderPerSensitivity = 5.0f;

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

// The Xbox 360's buttons_default. B is +stance: a tap crouches, held for cl_stanceHoldTime it goes prone.
// X is +usereload, which uses when there is something to use and reloads otherwise.
static constexpr Action aDefaultActions[] =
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

// buttons_lefty, the triggers and the bumpers the other way round.
static constexpr Action aLeftyActions[] =
{
    { BTN_LT,    "+attack"           },
    { BTN_RT,    "+speed"            },
    { BTN_LB,    "+frag"             },
    { BTN_RB,    "+smoke"            },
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

// buttons_finesthour. The whole dpad switches weapon, so there is no lean.
static constexpr Action aFinestHourActions[] =
{
    { BTN_RT,    "+attack"           },
    { BTN_LT,    "+speed"            },
    { BTN_RB,    "+frag"             },
    { BTN_LB,    "+smoke"            },
    { BTN_A,     "weapnext"          },
    { BTN_B,     "lowerstance"       },
    { BTN_X,     "+usereload"        },
    { BTN_Y,     "+moveup"           },
    { BTN_RS,    "+melee_breath"     },
    { BTN_LS,    "+breath_binoculars"},
    { BTN_BACK,  "+scores"           },
    { BTN_UP,    "weapnext"          },
    { BTN_DOWN,  "weapnext"          },
    { BTN_LEFT,  "weapnext"          },
    { BTN_RIGHT, "weapnext"          },
};

static constexpr std::span<const Action> aButtonLayouts[] = { aDefaultActions, aLeftyActions, aFinestHourActions };

// Commands that share a button. The hints may ask for any of them, a layout has one of each group.
static const std::vector<std::vector<std::string_view>> aSameButton
{
    { "+usereload", "+activate", "+reload" },
    { "+melee_breath", "+melee" },
    { "+breath_binoculars", "+holdbreath", "+binoculars" },
    { "+stance", "lowerstance", "+prone", "goprone", "gocrouch", "togglecrouch", "toggleprone" },
    { "+gostand", "+moveup", "raisestance" },
    { "+speed", "toggleads" },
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
    void* pQueEvent;
    uint8_t* pUiDisplay;
    int32_t* pMenuType;
    void* pUiMouseEvent;
    void(__cdecl* ItemRunScript)(uint8_t* pDisplay, uint8_t* pItem, const char* szScript);
    int32_t(__cdecl* ItemShown)(uint8_t* pItem, int32_t nFlag);
};

static EngineState game{};

static std::mutex mutexPad;
static PadState padShared{};

static std::atomic<int32_t> nStickLayout = 0;
static std::atomic<int32_t> nButtonLayout = 0;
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
static std::span<const Action> aActions = aDefaultActions;
static bool bPadInGame = false;

// First pad plugged in plays until unplugged. Only the pad thread opens and closes it.
static std::atomic<SDL_Gamepad*> pPad = nullptr;

// Set on the main thread every frame, sent on the pad thread. The left motor is in the low word.
static std::atomic<uint32_t> nVibrationMotors = 0;
static std::atomic<uint64_t> nVibrationUntil = 0;

static void SetVibration(const Motors& motors)
{
    const auto Speed = [](float f)
    {
        return static_cast<uint16_t>(std::clamp(f * nVibration / 100.0f, 0.0f, 1.0f) * 65535.0f);
    };

    nVibrationMotors = MAKELONG(Speed(motors.fLeft), Speed(motors.fRight));
    nVibrationUntil = GetTickCount64() + nVibrationMilliseconds;
}

static void SendVibration()
{
    auto* pRumblePad = pPad.load();
    if (!pRumblePad)
        return;

    // Duration 0 holds the motors until the next call. SDL skips the send when nothing changed.
    const auto nMotors = GetTickCount64() < nVibrationUntil ? nVibrationMotors.load() : 0;
    SDL_RumbleGamepad(pRumblePad, LOWORD(nMotors), HIWORD(nMotors), 0);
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

        SendVibration();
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

static std::optional<int32_t> ButtonWith(std::string_view command)
{
    for (const auto& action : aActions)
    {
        if (command == action.szCommand)
            return action.nButton;
    }

    return std::nullopt;
}

// The button a command sits on, for prompts.
export std::optional<int32_t> PadButtonFor(std::string_view command)
{
    if (const auto nButton = ButtonWith(command))
        return nButton;

    for (const auto& names : aSameButton)
    {
        if (std::ranges::find(names, command) == names.end())
            continue;

        for (const auto& name : names)
        {
            if (const auto nButton = ButtonWith(name))
                return nButton;
        }
    }

    return std::nullopt;
}

export bool IsSouthpaw()
{
    return nStickLayout == 1;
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
}

// Southpaw swaps the sticks, in the game only.
struct Sticks
{
    float fMoveX;
    float fMoveY;
    float fLookX;
    float fLookY;
};

// MAP_SQUARED: each axis times the stick's distance from centre, for finer small moves.
static void SquareStick(float& fX, float& fY)
{
    const auto fDistance = std::sqrt(fX * fX + fY * fY);
    fX *= fDistance;
    fY *= fDistance;
}

static Sticks SplitSticks(const PadState& state)
{
    const auto bSouthpaw = IsSouthpaw();

    Sticks sticks{};
    sticks.fMoveX = bSouthpaw ? state.fRightX : state.fLeftX;
    sticks.fMoveY = bSouthpaw ? state.fRightY : state.fLeftY;
    sticks.fLookX = bSouthpaw ? state.fLeftX : state.fRightX;
    sticks.fLookY = bSouthpaw ? state.fLeftY : state.fRightY;
    SquareStick(sticks.fMoveX, sticks.fMoveY);
    SquareStick(sticks.fLookX, sticks.fLookY);
    return sticks;
}

static void TickGame(const PadState& state)
{
    // Not while something is held, or it would never be let go.
    if (!nHeldGameButtons)
        aActions = aButtonLayouts[nButtonLayout];

    nStaleButtons &= state.nButtons;
    const auto nButtons = static_cast<uint16_t>(state.nButtons & ~nStaleButtons);
    const auto nPressed = static_cast<uint16_t>(nButtons & ~nHeldGameButtons);
    const auto nReleased = static_cast<uint16_t>(nHeldGameButtons & ~nButtons);
    const auto nAdsButton = static_cast<uint16_t>(1 << *ButtonWith("+speed"));

    // The mouse's aim toggle turns +speed the other way round.
    if (nPressed & nAdsButton)
        Exec("leaveads");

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

    bAdsHeld = (nButtons & nAdsButton) != 0;
    nHeldGameButtons = nButtons;
}

static uint16_t AddStickNav(const PadState& state)
{
    auto nButtons = state.nButtons;
    if (state.fLeftY > fStickPressed)
        nButtons |= 1 << BTN_UP;
    if (state.fLeftY < -fStickPressed)
        nButtons |= 1 << BTN_DOWN;
    if (state.fLeftX < -fStickPressed)
        nButtons |= 1 << BTN_LEFT;
    if (state.fLeftX > fStickPressed)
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

static uint32_t& StaticFlags(uint8_t* pWindow)
{
    return *reinterpret_cast<uint32_t*>(pWindow + nWindowStaticFlags);
}

static std::string_view Text(uint8_t* pWindow, ptrdiff_t nOffset)
{
    const auto* szText = *reinterpret_cast<const char**>(pWindow + nOffset);
    return szText ? szText : "";
}

static bool IsFocused(uint8_t* pWindow)
{
    constexpr auto nWanted = nWindowFocus | nWindowVisible;
    return (WindowFlags(pWindow) & nWanted) == nWanted;
}

// Topmost last.
static std::span<uint8_t*> OpenMenus()
{
    const auto nCount = *reinterpret_cast<int32_t*>(game.pUiDisplay + nDisplayMenuCount);
    return { reinterpret_cast<uint8_t**>(game.pUiDisplay + nDisplayMenus), static_cast<size_t>(nCount) };
}

static std::span<uint8_t*> MenuItems(uint8_t* pMenu)
{
    const auto nCount = *reinterpret_cast<int32_t*>(pMenu + nMenuItemCount);
    return { *reinterpret_cast<uint8_t***>(pMenu + nMenuItems), static_cast<size_t>(nCount) };
}

// Menu_GetFocused: the topmost open menu holding focus.
static uint8_t* FocusedMenu()
{
    const auto menus = OpenMenus();
    const auto it = std::find_if(menus.rbegin(), menus.rend(), IsFocused);
    return it == menus.rend() ? nullptr : *it;
}

static uint8_t* FocusedItem(uint8_t* pMenu)
{
    const auto items = MenuItems(pMenu);
    const auto it = std::find_if(items.begin(), items.end(), IsFocused);
    return it == items.end() ? nullptr : *it;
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

    const auto bOpen = pHoverMenu && (WindowFlags(pHoverMenu) & nWindowVisible);
    if (pHoverItem && bOpen && (WindowFlags(pHoverItem) & nWindowMouseOver))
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

// The options are two menus, the list on the right and over it the page it opened on the left, which takes
// the focus. For the pad the list keeps it until A goes into a page, and B comes back out. Only one side is
// highlighted at a time. A page is any menu the list opens, mods' own included. The list's Controls links are
// for the keyboard and mouse.
static constexpr std::string_view szOptionsList = "options_menu";
static constexpr std::string_view aControlsPages[] =
{
    "options_look", "options_move", "options_shoot", "options_misc", "options_control_defaults"
};

// Scripts are stored a quoted word at a time.
static constexpr std::string_view szOpenCommand = "\"open\" \"";

static bool bInPage = false;
static uint8_t* pLeftPage = nullptr;

static uint8_t* FindOptionsList()
{
    const auto menus = OpenMenus();
    const auto IsList = [](uint8_t* pMenu) { return Text(pMenu, nWindowName) == szOptionsList; };
    const auto it = std::find_if(menus.begin(), menus.end(), IsList);
    return it == menus.end() ? nullptr : *it;
}

static bool IsPage(uint8_t* pList, uint8_t* pMenu)
{
    const auto szOpen = std::string(szOpenCommand) + std::string(Text(pMenu, nWindowName)) + "\"";
    const auto Opens = [&szOpen](uint8_t* pItem)
    {
        return Text(pItem, nItemAction).find(szOpen) != std::string_view::npos;
    };
    return pMenu != pList && std::ranges::any_of(MenuItems(pList), Opens);
}

static bool StartsWithControlsPage(std::string_view text)
{
    const auto IsStart = [text](std::string_view page) { return text.starts_with(page); };
    return std::any_of(std::begin(aControlsPages), std::end(aControlsPages), IsStart);
}

static bool OpensControls(uint8_t* pItem)
{
    const auto action = Text(pItem, nItemAction);
    const auto n = action.find(szOpenCommand);
    return n != std::string_view::npos && StartsWithControlsPage(action.substr(n + szOpenCommand.size()));
}

// The arrows step over decoration. Set every frame, as vid_restart loads the menus anew.
static void SkipControls(uint8_t* pList)
{
    for (auto* pItem : MenuItems(pList))
    {
        if (!OpensControls(pItem))
            continue;

        StaticFlags(pItem) &= ~nWindowDecoration;
        if (!bPadActive)
            continue;

        StaticFlags(pItem) |= nWindowDecoration;
        WindowFlags(pItem) &= ~nWindowFocus;
    }
}

static void ClearRow(uint8_t* pMenu)
{
    if (auto* pItem = FocusedItem(pMenu))
        WindowFlags(pItem) &= ~nWindowFocus;
}

static void MoveFocus(uint8_t* pFrom, uint8_t* pTo)
{
    WindowFlags(pFrom) &= ~nWindowFocus;
    WindowFlags(pTo) |= nWindowFocus;
}

// The mouse gets the focus back where it expects it, on the page, or its rows would not take a click.
static void RestorePageFocus(uint8_t* pList)
{
    bInPage = false;
    if (pLeftPage && (WindowFlags(pLeftPage) & nWindowVisible) && FocusedMenu() == pList)
        MoveFocus(pList, pLeftPage);
    pLeftPage = nullptr;
}

static void SyncOptions()
{
    auto* pList = FindOptionsList();
    if (!pList)
    {
        bInPage = false;
        pLeftPage = nullptr;
        return;
    }

    SkipControls(pList);
    if (!bPadActive)
        return RestorePageFocus(pList);

    auto* pPage = FocusedMenu();
    if (!pPage || !IsPage(pList, pPage))
        return;

    if (bInPage)
        return ClearRow(pList);

    ClearRow(pPage);
    MoveFocus(pPage, pList);
    pLeftPage = pPage;

    // Left open by the mouse.
    if (StartsWithControlsPage(Text(pPage, nWindowName)))
        WindowFlags(pPage) &= ~nWindowVisible;
}

static void EnterPage()
{
    auto* pMenu = FocusedMenu();
    if (pMenu && Text(pMenu, nWindowName) == szOptionsList)
        bInPage = true;
}

// SyncOptions does the rest. False outside a page, where B is Escape.
static bool LeavePage()
{
    auto* pMenu = FocusedMenu();
    auto* pList = FindOptionsList();
    if (!bInPage || !pMenu || !pList || !IsPage(pList, pMenu))
        return false;

    bInPage = false;
    return true;
}

static uint8_t* pSeenMenu = nullptr;

// Whether the pad can step back onto the row used last.
static bool HasLastItem(uint8_t* pMenu)
{
    const auto items = MenuItems(pMenu);
    const auto nLast = *reinterpret_cast<int32_t*>(pMenu + nMenuCursorItem);
    if (nLast < 0 || static_cast<size_t>(nLast) >= items.size())
        return false;

    return !(StaticFlags(items[nLast]) & nWindowDecoration) && game.ItemShown(items[nLast], nShowDvarFlag);
}

// A menu starts highlighted once the pad is in use. The menu's own arrows pick the first item, or step
// off the last one used and back. True when it acted, so the press that woke it does nothing else.
static bool UpdateMenuFocus()
{
    SyncOptions();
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

    const auto bHasLast = HasLastItem(pMenu);
    if (!bHasLast)
        *reinterpret_cast<int32_t*>(pMenu + nMenuCursorItem) = -1;

    Tap(nKeyDownArrow);
    if (bHasLast)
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
    const auto nButtons = AddStickNav(state);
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
    {
        if (game.pUiDisplay)
            EnterPage();
        Tap(nKeyEnter);
    }

    const auto bBack = (nPressed & ((1 << BTN_B) | (1 << BTN_START))) != 0;
    if (bBack && !(game.pUiDisplay && LeavePage()))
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

static bool bRumbles = false;

// Rumbles run on without a pad in use too, so they are over in time.
static void UpdateVibration()
{
    if (!bRumbles)
        return;

    const auto bPlaying = *game.pClientState == nStateActive;
    if (!bPlaying)
        StopAllRumbles();

    const auto motors = UpdateRumbles();
    const auto bMenu = (*game.pKeyCatchers & (nCatcherConsole | nCatcherUi)) != 0;
    const auto bFelt = bPlaying && !bMenu && bPadActive && !GameInputBlocked();
    SetVibration(bFelt ? motors : Motors{});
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
    UpdateVibration();

    const auto bBlocked = GameInputBlocked().load();
    if (bBlocked || !state.bConnected)
    {
        if (nHeldGameButtons)
            ReleaseGameButtons();

        nHeldMenuButtons = state.nButtons;
        nStaleButtons = state.nButtons;
        return;
    }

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
    const auto fPitchAxis = bInvertY ? fLookY : -fLookY;
    const auto fYawAxis = bInvertX ? fLookX : -fLookX;
    const auto turn = AimFrame({ fDelta, fPitchAxis, fYawAxis, fSensitivity / fSliderPerSensitivity, bAdsHeld });
    game.pViewAngles[0] += turn.fPitch;
    game.pViewAngles[1] += turn.fYaw;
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

    auto queEvent = hook::pattern(szQueEventPattern);
    game.pQueEvent = queEvent.empty() ? nullptr : queEvent.get_first();

    const auto bFound = game.pClientState && game.pKeyCatchers && game.pQueEvent;
    return bFound && CanAddCommand();
}

static SafetyHookMid CreateCmdHook{};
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

static SafetyHookMid CursorDrawHook{};
static uintptr_t nCursorDrawEndAddress = 0;

// A line's width is measured once and kept, so a prompt that changed with the device sat off centre.
// Zero has it measured again.
static void RemeasureText()
{
    static bool bMeasuredForPad = false;
    if (bMeasuredForPad == bPadActive)
        return;

    bMeasuredForPad = bPadActive;
    for (auto* pMenu : LoadedMenus(game.pUiDisplay))
    {
        for (auto* pItem : MenuItems(pMenu))
            *reinterpret_cast<float*>(pItem + nItemTextWidth) = 0.0f;
    }
}

static float ItemCoord(uint8_t* pItem, ptrdiff_t nOffset)
{
    return *reinterpret_cast<const float*>(pItem + nOffset);
}

// The arrows step through the items in file order, which Back2Fronts does not keep in line with the screen.
// Buttons go back into column by column, top to bottom order, in the places they held. Columns keep the order
// they first appear in, so a side column such as Back2Fronts Info comes last. Nothing else moves.
static void SortColumns(uint8_t* pMenu)
{
    const auto items = MenuItems(pMenu);
    std::map<float, size_t> columns;
    std::vector<size_t> slots;
    for (size_t i = 0; i < items.size(); i++)
    {
        if (Text(items[i], nItemAction).empty())
            continue;

        columns.try_emplace(ItemCoord(items[i], nItemX), columns.size());
        slots.push_back(i);
    }

    auto& nCursor = *reinterpret_cast<int32_t*>(pMenu + nMenuCursorItem);
    const auto bCursor = nCursor >= 0 && static_cast<size_t>(nCursor) < items.size();
    auto* pCursorItem = bCursor ? items[nCursor] : nullptr;

    std::vector<uint8_t*> buttons;
    for (const auto nSlot : slots)
        buttons.push_back(items[nSlot]);

    const auto Place = [&columns](uint8_t* pItem)
    {
        return std::pair(columns[ItemCoord(pItem, nItemX)], ItemCoord(pItem, nItemY));
    };
    std::ranges::stable_sort(buttons, {}, Place);
    for (size_t i = 0; i < slots.size(); i++)
        items[slots[i]] = buttons[i];

    if (pCursorItem)
        nCursor = static_cast<int32_t>(std::ranges::find(items, pCursorItem) - items.begin());
}

// The cursor hides while the pad is the last device used, and shows again when the mouse moves.
static void CursorDraw_Hook(SafetyHookContext& ctx)
{
    // Here too, as the menu tick stops when the pad is unplugged.
    for (auto* pMenu : OpenMenus())
        SortColumns(pMenu);
    SyncOptions();
    RemeasureText();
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
    auto itemShown = hook::pattern(szItemShownPattern);
    if (uiRefresh.empty() || uiMouseEvent.empty() || menuMouseMove.empty() || itemRunScript.empty() ||
        itemShown.empty())
        return LogWarn("Controller: UI_Refresh not found, menus keep the cursor and start unhighlighted");

    game.pUiDisplay = *uiRefresh.get_first<uint8_t*>(nUiDisplayOperand);
    game.pMenuType = *uiRefresh.get_first<int32_t*>(nMenuTypeOperand);
    game.pUiMouseEvent = uiMouseEvent.get_first();
    game.ItemRunScript = reinterpret_cast<decltype(game.ItemRunScript)>(itemRunScript.get_first());
    game.ItemShown = reinterpret_cast<decltype(game.ItemShown)>(itemShown.get_first());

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
    bRumbles = InstallRumbles();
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
            BindInt(nButtonLayout, PREF_BUTTONLAYOUT);
            BindFloat(fSensitivity, PREF_LOOKSENSITIVITY);
            BindBool(bInvertX, PREF_INVERTXAXIS);
            BindBool(bInvertY, PREF_INVERTYAXIS);
            BindInt(nVibration, PREF_VIBRATION);
            InstallHooks();
        }, 110);

        OverlordFix::onShutdownEvent() += []()
        {
            nVibrationUntil = 0;
            SendVibration();
        };
    }
} Controller;
