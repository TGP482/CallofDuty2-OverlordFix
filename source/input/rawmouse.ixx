module;

#include <common.hxx>
#include <atomic>

export module rawmouse;

import common;
import logging;

// IN_MouseMove turns the pointer's offset from the window centre into look, so Windows' pointer speed
// and acceleration sit between the mouse and the aim, and a fast flick stops at the screen edge. Raw
// counts go to the same CL_MouseEvent instead, so sensitivity, m_pitch, m_yaw and cl_mouseAccel still apply.
static constexpr auto szMouseMovePattern = "83 EC 08 FF 15 ? ? ? ? 3B 05 ? ? ? ? 75 ? 8D 04 24 50 FF 15 ? ? ? ? "
    "8B 0D ? ? ? ? 8B 15 ? ? ? ? 51 52 FF 15 ? ? ? ? 8B 15 ? ? ? ? 8B 04 24 8B 0D ? ? ? ? 2B C2 "
    "8B 54 24 04 2B D1 85 C0 75 04 85 D2 74 05 E8";

// The game window, the window centre and the CL_MouseEvent call, inside IN_MouseMove.
static constexpr ptrdiff_t nWindowOperand = 11;
static constexpr ptrdiff_t nCentreYOperand = 29;
static constexpr ptrdiff_t nCentreXOperand = 35;
static constexpr ptrdiff_t nMouseEventCall = 78;

// Longer than any frame: the game stopped asking, so the pointer was free in between.
static constexpr uint64_t nStaleMilliseconds = 250;

struct MouseMoveState
{
    HWND* pWindow;
    int32_t* pCentreX;
    int32_t* pCentreY;
    void* pMouseEvent;
};

static MouseMoveState game{};

static std::atomic<int32_t> nAccumX = 0;
static std::atomic<int32_t> nAccumY = 0;
static std::atomic<bool> bRawReady = false;

static SafetyHookInline MouseMoveHook{};

// RIDEV_INPUTSINK delivers without focus too, so the game being in front is checked here.
static LRESULT CALLBACK RawWndProc(HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    if (nMessage != WM_INPUT || !IsForeground())
        return DefWindowProcW(hWnd, nMessage, wParam, lParam);

    RAWINPUT input{};
    UINT nSize = sizeof(input);
    const auto hInput = reinterpret_cast<HRAWINPUT>(lParam);
    const auto nRead = GetRawInputData(hInput, RID_INPUT, &input, &nSize, sizeof(RAWINPUTHEADER));

    const auto bMouse = nRead != static_cast<UINT>(-1) && input.header.dwType == RIM_TYPEMOUSE;
    if (bMouse && (input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0)
    {
        nAccumX += input.data.mouse.lLastX;
        nAccumY += input.data.mouse.lLastY;
    }

    return DefWindowProcW(hWnd, nMessage, wParam, lParam);
}

// A message only window of our own: the renderer makes a new game window on every vid_restart.
static void InputThread()
{
    WNDCLASSEXW windowClass{ sizeof(windowClass) };
    windowClass.lpfnWndProc = RawWndProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"OverlordFixRawInput";
    RegisterClassExW(&windowClass);

    const auto hWnd = CreateWindowExW(0, windowClass.lpszClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
        windowClass.hInstance, nullptr);

    // Generic desktop page, mouse.
    RAWINPUTDEVICE device{ 0x01, 0x02, RIDEV_INPUTSINK, hWnd };
    if (!hWnd || !RegisterRawInputDevices(&device, 1, sizeof(device)))
        return LogWarn("RawMouse: raw input unavailable, the pointer drives the view");

    bRawReady = true;

    for (MSG message{}; GetMessageW(&message, nullptr, 0, 0) > 0; )
        DispatchMessageW(&message);
}

static void MouseEvent(int32_t nX, int32_t nY)
{
    auto* pFunction = game.pMouseEvent;
    __asm
    {
        mov eax, nX
        mov edx, nY
        call pFunction
    }
}

// The centring stays, it keeps the pointer inside the window while the game holds it; only the deltas
// change source.
static void RawMouseMove()
{
    static uint64_t nLastMove = 0;
    const auto nNow = GetTickCount64();
    const auto bStale = nNow - nLastMove > nStaleMilliseconds;
    nLastMove = nNow;

    if (GetForegroundWindow() != *game.pWindow)
        return;

    SetCursorPos(*game.pCentreX, *game.pCentreY);

    const auto nX = nAccumX.exchange(0);
    const auto nY = nAccumY.exchange(0);
    if (!bStale && (nX || nY))
        MouseEvent(nX, nY);
}

// The F10 panel's pointer moves freely, and nothing builds up for the view behind it.
static void __cdecl MouseMove_Hook()
{
    if (GameInputBlocked())
    {
        nAccumX = 0;
        nAccumY = 0;
        return;
    }

    if (bRawReady)
        RawMouseMove();
    else
        MouseMoveHook.ccall();
}

static void InstallHook()
{
    auto pattern = hook::pattern(szMouseMovePattern);
    if (pattern.empty())
        return LogWarn("RawMouse: IN_MouseMove not found");

    auto* pCall = pattern.get_first<uint8_t>(nMouseEventCall);
    game.pWindow = *pattern.get_first<HWND*>(nWindowOperand);
    game.pCentreX = *pattern.get_first<int32_t*>(nCentreXOperand);
    game.pCentreY = *pattern.get_first<int32_t*>(nCentreYOperand);
    game.pMouseEvent = pCall + 5 + *reinterpret_cast<int32_t*>(pCall + 1);

    std::thread(InputThread).detach();
    MouseMoveHook = safetyhook::create_inline(pattern.get_first(), MouseMove_Hook);
}

class RawMouse
{
public:
    RawMouse()
    {
        OverlordFix::onInitEvent() += []()
        {
            InstallHook();
        };
    }
} RawMouse;
