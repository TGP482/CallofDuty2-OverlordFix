module;

#include <common.hxx>
#include <intrin.h>

export module renderthread;

import common;
import engine;
import logging;

// vid_restart unloads the renderer while the render thread waits in the exe, then wakes it to return into the dll.
// The game counts on the dll loading at the same address again. When it moved, the thread starts over in the new one.

// The render thread's wait, from its start.
static constexpr auto szWaitPattern = "A1 ? ? ? ? 50 FF 15 ? ? ? ? 8B 0D ? ? ? ? 6A FF 51 FF 15 ? ? ? ? C3";

// The render thread's main function, which never returns.
static constexpr auto szThreadPattern = "55 8B EC 6A 02 FF 15 ? ? ? ? 6A 00 50 E8";

static SafetyHookInline WaitHook{};
static void* pRenderThread = nullptr;

static void __cdecl Wait_Hook()
{
    const auto hBefore = hRenderer;
    WaitHook.ccall<void>();

    if (hRenderer == hBefore || !pRenderThread)
        return;

    *static_cast<void* volatile*>(_AddressOfReturnAddress()) = pRenderThread;
    LogInfo("RenderThread: renderer moved, thread restarted");
}

class RenderThread
{
public:
    RenderThread()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto wait = hook::pattern(szWaitPattern);
            if (wait.empty())
                return LogWarn("RenderThread: wait not found");

            WaitHook = safetyhook::create_inline(wait.get_first(), Wait_Hook);
        };

        OverlordFix::onRendererLoadEvent() += []()
        {
            auto thread = hook::module_pattern(hRenderer, szThreadPattern);
            pRenderThread = thread.empty() ? nullptr : thread.get_first();
        };
    }
} RenderThread;
