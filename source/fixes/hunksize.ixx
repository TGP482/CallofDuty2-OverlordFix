module;

#include <common.hxx>

export module hunksize;

import common;
import logging;

// The hunk holds each level's data, 200 MB by default. Back2Fronts' levels need more and its readme asks the
// player to raise com_hunkMegs by hand. The game now gets the most that dvar allows on its own.

// Hunk_InitMemory right after reading com_hunkMegs, the megabytes in EAX ahead of the shift to bytes.
static constexpr auto szHunkSizePattern = "8B 40 08 6A 04 C1 E0 14 68 00 10 00 00 50";
static constexpr ptrdiff_t nHunkSizeHook = 3;

static constexpr uintptr_t nMinHunkMegs = 512;

static SafetyHookMid HunkSizeHook{};

class HunkSize
{
public:
    HunkSize()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto pattern = hook::pattern(szHunkSizePattern);
            if (pattern.size() != 1)
                return LogWarn("HunkSize: hunk setup not found, com_hunkMegs stays as set");

            HunkSizeHook = safetyhook::create_mid(pattern.get_first(nHunkSizeHook), [](SafetyHookContext& ctx)
            {
                ctx.eax = (std::max)(ctx.eax, nMinHunkMegs);
            });
        };
    }
} HunkSize;
