module;

#include <common.hxx>
#include <cstring>
#include <string_view>

export module prompts;

import common;
import controller;
import logging;

// Every hint that names a key ("Press [{+usereload}] to pick up", stance and breath hints, script
// hint strings) and the scripts' own getKeyBinding ask one lookup for the keys bound to a command.
// While the pad is in use it answers with the button instead, as the Xbox 360 version does with its
// KEY_BUTTON_ names. The command and the answer are on the stack, the count of keys comes back in EAX.
static constexpr auto szKeyBindingPattern = "53 55 8B 6C 24 10 56 8D 9D 80 00 00 00 57 C6 45 00 00 C6 03 00";

// The answer holds two names of this size.
static constexpr size_t nNameSize = 128;

// Scripts take no spaces in a key name, consolestrings puts them back.
static constexpr const char* aLabels[BTN_COUNT] =
{
    "A", "B", "X", "Y",
    "LB", "RB", "LT", "RT",
    "BACK", "START", "LS", "RS",
    "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT",
};

// Nothing is pushed yet at the hooked entry, so a bare return leaves the stack as the caller set it.
static __declspec(naked) void ReturnToCaller()
{
    __asm ret
}

static const char* LabelFor(std::string_view command)
{
    static constexpr std::array<std::string_view, 4> aMoves{ "+forward", "+back", "+moveleft", "+moveright" };

    if (std::ranges::find(aMoves, command) != aMoves.end())
        return IsSouthpaw() ? "RIGHT_STICK" : "LEFT_STICK";
    if (command == "+lookup")
        return IsSouthpaw() ? "LEFT_STICK" : "RIGHT_STICK";

    const auto nButton = PadButtonFor(command);
    return nButton ? aLabels[*nButton] : nullptr;
}

static void KeyBinding_Hook(SafetyHookContext& ctx)
{
    const auto* szCommand = *reinterpret_cast<const char**>(ctx.esp + 4);
    auto* szAnswer = *reinterpret_cast<char**>(ctx.esp + 8);
    if (!IsPadActive() || !szCommand || !szAnswer)
        return;

    const auto* szLabel = LabelFor(szCommand);
    if (!szLabel)
        return;

    strncpy_s(szAnswer, nNameSize, szLabel, _TRUNCATE);
    szAnswer[nNameSize] = '\0';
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
                return LogWarn("Prompts: key name lookup not found");

            KeyBindingHook = safetyhook::create_mid(pattern.get_first(), KeyBinding_Hook);
        };
    }
} Prompts;
