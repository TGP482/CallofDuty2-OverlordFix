module;

#include <common.hxx>

export module altf4;

import common;
import logging;

// The game's windows have no system menu, so Windows never turns Alt+F4 into a close; the window
// procedure catches the key itself. Steam's close does arrive as WM_CLOSE, where the game only queues
// "quit" and lets DefWindowProc destroy the window, so the renderer shuts down without one and the
// process is left running. Both run Com_Quit_f right there, as the console's quit would.

// MainWndProc, its arguments on the stack.
static constexpr auto szWndProcPattern = "55 8B EC 83 E4 F8 83 EC 3C 53 56 57 6A 02 FF 15";

// MainWndProc's WM_CLOSE case.
static constexpr auto szWmClosePattern = "B8 ? ? ? ? C7 05 ? ? ? ? 01 00 00 00 E8 ? ? ? ? E9 ? ? ? ? "
    "81 FE 12 01 00 00";

// Com_Quit_f opens by printing "quitting...".
static constexpr auto szQuitPattern = "56 68 ? ? ? ? E8 ? ? ? ? 83 C4 04 68 ? ? ? ? FF 15";

// Bit 29 of a key message's lParam is set while Alt is held.
static constexpr LPARAM nAltDown = 1 << 29;

struct WndProcArgs
{
    void* pReturn;
    HWND hWnd;
    UINT nMessage;
    WPARAM wParam;
    LPARAM lParam;
};

using Quit_t = void(__cdecl*)();

static Quit_t Quit = nullptr;
static SafetyHookMid WndProcHook{};
static SafetyHookMid WmCloseHook{};

// On F4 coming up, so the key does not carry on to whichever window is in front next.
static void WndProc_Hook(SafetyHookContext& ctx)
{
    const auto* pArgs = reinterpret_cast<const WndProcArgs*>(ctx.esp);
    const auto bF4Up = pArgs->nMessage == WM_SYSKEYUP && pArgs->wParam == VK_F4;
    if (bF4Up && (pArgs->lParam & nAltDown))
        Quit();
}

static void InstallHooks()
{
    auto wndProc = hook::pattern(szWndProcPattern);
    auto wmClose = hook::pattern(szWmClosePattern);
    auto quit = hook::pattern(szQuitPattern);
    if (wndProc.empty() || wmClose.empty() || quit.empty())
        return LogWarn("AltF4: window procedure not found");

    Quit = reinterpret_cast<Quit_t>(quit.get_first());
    WndProcHook = safetyhook::create_mid(wndProc.get_first(), WndProc_Hook);
    WmCloseHook = safetyhook::create_mid(wmClose.get_first(), [](SafetyHookContext&)
    {
        Quit();
    });
}

class AltF4
{
public:
    AltF4()
    {
        OverlordFix::onInitEvent() += []()
        {
            InstallHooks();
        };
    }
} AltF4;
