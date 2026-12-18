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
}

// R_CreateRenderThread's CreateThread call: the exe's only one. It passes 0, the 64 KB default of the exe's header,
// too little for overlays that hook Present (OBS, RTSS) and overflowed the render thread.
static constexpr auto szCreateThreadPattern = "50 68 ? ? ? ? 6A 00 6A 00 FF 15 ? ? ? ? 85 C0 A3 ? ? ? ? 0F 95 C0 5E C3";
static constexpr ptrdiff_t nCreateThreadCall = 10;
static constexpr SIZE_T nRenderThreadStack = 1024 * 1024;

struct CreateThreadArgs
{
    LPSECURITY_ATTRIBUTES pAttributes;
    SIZE_T nStackSize;
    LPTHREAD_START_ROUTINE pStart;
    LPVOID pParameter;
    DWORD nCreationFlags;
    LPDWORD pThreadId;
};

static SafetyHookMid CreateThreadHook{};

static void CreateThread_Hook(SafetyHookContext& ctx)
{
    auto* pArgs = reinterpret_cast<CreateThreadArgs*>(ctx.esp);
    if (pArgs->nStackSize >= nRenderThreadStack)
        return;

    pArgs->nStackSize = nRenderThreadStack;
    pArgs->nCreationFlags |= STACK_SIZE_PARAM_IS_A_RESERVATION;
}

class RenderThread
{
public:
    RenderThread()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto create = hook::pattern(szCreateThreadPattern);
            if (create.empty())
                LogWarn("RenderThread: CreateThread call not found");
            else
                CreateThreadHook = safetyhook::create_mid(create.get_first(nCreateThreadCall), CreateThread_Hook);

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
