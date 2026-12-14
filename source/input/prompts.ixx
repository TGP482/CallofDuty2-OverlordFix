module;

#include <common.hxx>
#include <cstring>
#include <optional>

export module prompts;

import common;
import controller;
import logging;

// Every hint that names a key ("Press [{+usereload}] to pick up", stance and breath hints, script
// hint strings) asks CG_GetKeyBindingString for the keys bound to a command. While the pad is in use
// it answers with the button instead, as the Xbox 360 version does with its KEY_BUTTON_ names.
// Command in ECX, the 256 byte answer in ESI, the count of keys found back in EAX.
static constexpr auto szKeyBindingPattern = "81 EC 00 01 00 00 53 57 8D 44 24 08 50 51 E8";
static constexpr size_t nAnswerSize = 256;

static constexpr const char* aLabels[BTN_COUNT] =
{
    "A", "B", "X", "Y",
    "LB", "RB", "LT", "RT",
    "BACK", "START", "LS", "RS",
    "DPAD UP", "DPAD DOWN", "DPAD LEFT", "DPAD RIGHT",
};

// Nothing is pushed yet at the hooked entry, so a bare return leaves the stack as the caller set it.
static __declspec(naked) void ReturnToCaller()
{
    __asm ret
}

static void KeyBinding_Hook(SafetyHookContext& ctx)
{
    if (!IsPadActive() || !ctx.ecx || !ctx.esi)
        return;

    const auto nButton = PadButtonFor(reinterpret_cast<const char*>(ctx.ecx));
    if (!nButton)
        return;

    auto* szAnswer = reinterpret_cast<char*>(ctx.esi);
    strncpy_s(szAnswer, nAnswerSize, aLabels[*nButton], _TRUNCATE);
    ctx.eax = 1;
    ctx.eip = reinterpret_cast<uintptr_t>(&ReturnToCaller);
}

static SafetyHookMid KeyBindingHook{};

class Prompts
{
public:
    Prompts()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto pattern = hook::pattern(szKeyBindingPattern);
            if (pattern.empty())
                return LogWarn("Prompts: CG_GetKeyBindingString not found");

            KeyBindingHook = safetyhook::create_mid(pattern.get_first(), KeyBinding_Hook);
        };
    }
} Prompts;
