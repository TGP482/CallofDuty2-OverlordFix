module;

#include <common.hxx>

export module menucursor;

import common;
import displaymode;
import logging;
import ultrawide;

// UI_MouseEvent moves the cursor one unit of the 640x480 menu space per mouse count, so the higher the
// resolution the faster it crosses the screen. Scaled by the size the menu is drawn at, a count is a pixel.

static constexpr float fVirtualWidth = 640.0f;
static constexpr float fVirtualHeight = 480.0f;

// UI_MouseEvent from its start, dx in EAX and dy in EDX.
static constexpr auto szMouseEventPattern = "8B 0D ? ? ? ? 03 C8 89 0D ? ? ? ? 79 04 33 C9 EB 0D";

static SafetyHookMid MouseEventHook{};

// One unit of menu space in pixels, menus being held to 16:9.
struct MenuUnit
{
    float fWidth;
    float fHeight;
};

static MenuUnit ReadMenuUnit()
{
    RECT client{};
    const auto hWnd = GameWindow();
    if (!hWnd || !GetClientRect(hWnd, &client) || client.right <= 0 || client.bottom <= 0)
        return { 1.0f, 1.0f };

    const auto fHeight = static_cast<float>(client.bottom);
    const auto fWidth = (std::min)(static_cast<float>(client.right), fHeight * fWidescreen);
    return { fWidth / fVirtualWidth, fHeight / fVirtualHeight };
}

// The remainder is carried, so slow movement is not rounded away.
static int32_t ToMenuUnits(uintptr_t nCounts, float fUnit, float& fCarry)
{
    fCarry += static_cast<float>(static_cast<int32_t>(nCounts)) / fUnit;
    const auto nUnits = static_cast<int32_t>(fCarry);
    fCarry -= static_cast<float>(nUnits);
    return nUnits;
}

static void MouseEvent_Hook(SafetyHookContext& ctx)
{
    static float fCarryX = 0.0f;
    static float fCarryY = 0.0f;

    const auto unit = ReadMenuUnit();
    ctx.eax = ToMenuUnits(ctx.eax, unit.fWidth, fCarryX);
    ctx.edx = ToMenuUnits(ctx.edx, unit.fHeight, fCarryY);
}

class MenuCursor
{
public:
    MenuCursor()
    {
        // After the controller, which looks for the same code.
        OverlordFix::onInitEvent().add([]()
        {
            auto mouseEvent = hook::pattern(szMouseEventPattern);
            if (mouseEvent.empty())
                return LogWarn("MenuCursor: UI_MouseEvent not found");

            MouseEventHook = safetyhook::create_mid(mouseEvent.get_first(), MouseEvent_Hook);
        }, 120);
    }
} MenuCursor;
