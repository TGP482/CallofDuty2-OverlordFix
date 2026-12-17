module;

#include <common.hxx>

export module menucursor;

import common;
import displaymode;
import logging;
import ultrawide;

// UI_MouseEvent moves the cursor one unit of the 640x480 menu space per mouse count, so the higher the
// resolution the faster it crosses the screen. Scaled by the size the menu is drawn at, a count is a pixel.
// The cursor is drawn 32 by 32 in that space, which is a third too wide at 16:9.

static constexpr float fVirtualWidth = 640.0f;
static constexpr float fVirtualHeight = 480.0f;

// UI_MouseEvent from its start, dx in EAX and dy in EDX.
static constexpr auto szMouseEventPattern = "8B 0D ? ? ? ? 03 C8 89 0D ? ? ? ? 79 04 33 C9 EB 0D";

// UI_Refresh's cursor, up to its UI_DrawHandlePic call: x, y, width and height on the stack.
static constexpr auto szDrawCursorPattern = "DB 05 ? ? ? ? 50 6A 00 D8 25 ? ? ? ? 68 00 00 00 42 68 00 00 00 42";
static constexpr ptrdiff_t nDrawCursorCall = 0x36;

struct CursorRect
{
    float fX;
    float fY;
    float fWidth;
    float fHeight;
};

static SafetyHookMid MouseEventHook{};
static SafetyHookMid DrawCursorHook{};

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

// The point of the cursor is the middle of its picture, so it narrows around that.
static void DrawCursor_Hook(SafetyHookContext& ctx)
{
    auto* pCursor = reinterpret_cast<CursorRect*>(ctx.esp);
    const auto unit = ReadMenuUnit();
    const auto fWidth = pCursor->fHeight * unit.fHeight / unit.fWidth;
    pCursor->fX += (pCursor->fWidth - fWidth) * 0.5f;
    pCursor->fWidth = fWidth;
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
            auto drawCursor = hook::pattern(szDrawCursorPattern);
            if (mouseEvent.empty() || drawCursor.empty())
                return LogWarn("MenuCursor: UI_MouseEvent not found");

            MouseEventHook = safetyhook::create_mid(mouseEvent.get_first(), MouseEvent_Hook);
            DrawCursorHook = safetyhook::create_mid(drawCursor.get_first(nDrawCursorCall), DrawCursor_Hook);
        }, 120);
    }
} MenuCursor;
