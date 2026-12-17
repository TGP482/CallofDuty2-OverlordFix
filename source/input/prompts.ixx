module;

#include <common.hxx>
#include <charconv>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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

// The scripts' getKeyBinding, at its call of that lookup. The command and the answer are still on the stack after it.
static constexpr auto szScriptKeysPattern = "51 56 E8 ? ? ? ? 8B F8 E8 ? ? ? ? 8D 74 24 10 E8";
static constexpr ptrdiff_t nScriptKeysAnswered = 7;

// SEH_StringEd_GetString: the reference in EAX, the text back in EAX. Nothing is pushed yet at its start.
static constexpr auto szGetStringPattern = "83 EC 20 53 56 33 DB 8B C8 57 C7 44 24 28 0F 00 00 00";

// SEH_LocalizeTextMessage, and the drawing of one row of on screen messages.
static constexpr auto szLocalizeMessagePattern = "A1 ? ? ? ? 81 EC 20 08 00 00 53 55 40 25 01 00 00 80";
static constexpr auto szDrawRowPattern = "83 EC 10 DB 44 24 1C 8B 44 24 2C 53 89 44 24 10";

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

static const char* LabelFor(std::string_view command)
{
    static constexpr std::array<std::string_view, 4> aMoves{ "+forward", "+back", "+moveleft", "+moveright" };

    if (std::ranges::find(aMoves, command) != aMoves.end())
        return IsSouthpaw() ? "RIGHT STICK" : "LEFT STICK";
    if (command == "+lookup")
        return IsSouthpaw() ? "LEFT STICK" : "RIGHT STICK";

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
static void* pKeyNames = nullptr;

// Found once, ahead of the hook consolestrings puts on it.
export void* FindGetString()
{
    static auto pattern = hook::pattern(szGetStringPattern);
    return pattern.empty() ? nullptr : pattern.get_first();
}

static const char* GetString(const char* szReference)
{
    auto* pFunction = FindGetString();
    const char* szText = nullptr;
    __asm
    {
        mov eax, szReference
        call pFunction
        mov szText, eax
    }
    return szText;
}

// A script keeps the answer, so it gets a reference that names the command instead of the key, and the key is
// looked up when the text is shown. Hex, as a reference takes letters, digits and underscores only.
static constexpr std::string_view svReference = "BOUND_KEY_";

static std::string MakeReference(std::string_view command)
{
    std::string reference(svReference);
    for (const uint8_t nCharacter : command)
        reference += std::format("{:02X}", nCharacter);
    return reference;
}

static std::string CommandOf(std::string_view reference)
{
    std::string command;
    for (size_t i = svReference.size(); i + 2 <= reference.size(); i += 2)
    {
        uint8_t nCharacter = 0;
        std::from_chars(reference.data() + i, reference.data() + i + 2, nCharacter, 16);
        command += static_cast<char>(nCharacter);
    }
    return command;
}

// The button or the key a command is on right now.
static std::string KeyText(const std::string& command)
{
    char szNames[2 * nNameSize]{};
    reinterpret_cast<int32_t(__cdecl*)(const char*, char*)>(pKeyNames)(command.c_str(), szNames);

    // One character is the key itself, longer names have a string in each language.
    const auto* szText = szNames[0] && szNames[1] ? GetString(szNames) : nullptr;
    return szText ? szText : szNames;
}

// On screen messages are stored as text once and drawn from that. A mark, one of the characters 1 to 8, holds
// the key's place in the stored text, and each draw puts the key in.
static constexpr size_t nMarks = 8;
static std::array<std::string, nMarks> markCommands;
static bool bLocalizingMessage = false;

static char MarkFor(const std::string& command)
{
    static size_t nNext = 0;

    auto mark = std::ranges::find(markCommands, command);
    if (mark == markCommands.end())
    {
        mark = markCommands.begin() + nNext;
        *mark = command;
        nNext = (nNext + 1) % nMarks;
    }
    return static_cast<char>(mark - markCommands.begin() + 1);
}

static bool IsMark(uint16_t nCell)
{
    const size_t nCharacter = nCell & 0xFF;
    return nCharacter >= 1 && nCharacter <= nMarks && !markCommands[nCharacter - 1].empty();
}

// A cell is the character with its color in the high byte.
static const std::vector<uint16_t>& FillMarks(std::span<const uint16_t> cells)
{
    static std::vector<uint16_t> row;
    row.clear();
    for (const auto nCell : cells)
    {
        if (!IsMark(nCell))
        {
            row.push_back(nCell);
            continue;
        }

        for (const uint8_t nCharacter : KeyText(markCommands[(nCell & 0xFF) - 1]))
            row.push_back(static_cast<uint16_t>((nCell & 0xFF00) | nCharacter));
    }

    while (row.size() > cells.size() && (row.back() & 0xFF) == ' ')
        row.pop_back();
    return row;
}

// Null when the reference is not one of ours.
export const char* ScriptKeyText(std::string_view reference)
{
    static std::string text;
    if (!reference.starts_with(svReference))
        return nullptr;

    const auto command = CommandOf(reference);
    text = bLocalizingMessage ? std::string(1, MarkFor(command)) : KeyText(command);
    return text.c_str();
}

static void ScriptKeys_Hook(SafetyHookContext& ctx)
{
    const auto* szCommand = *reinterpret_cast<const char**>(ctx.esp);
    auto* szAnswer = *reinterpret_cast<char**>(ctx.esp + 4);
    if (ctx.eax && szCommand)
        strncpy_s(szAnswer, nNameSize, MakeReference(szCommand).c_str(), _TRUNCATE);
}

static SafetyHookInline LocalizeMessageHook{};

static const char* __cdecl LocalizeMessage_Hook(const char* szText, const char* szContext, int32_t nErrorLevel)
{
    // "game message" or "bold game message", what iprintln and iprintlnbold print.
    bLocalizingMessage = szContext && strstr(szContext, "game message");
    const auto* szLocalized = LocalizeMessageHook.ccall<const char*>(szText, szContext, nErrorLevel);
    bLocalizingMessage = false;
    return szLocalized;
}

// The row's cells and their count are the fifth and sixth arguments.
static void DrawRow_Hook(SafetyHookContext& ctx)
{
    auto& pCells = *reinterpret_cast<const uint16_t**>(ctx.esp + 0x14);
    auto& nCount = *reinterpret_cast<int32_t*>(ctx.esp + 0x18);
    if (!pCells || nCount <= 0)
        return;

    const std::span cells(pCells, nCount);
    if (std::ranges::none_of(cells, IsMark))
        return;

    const auto& row = FillMarks(cells);
    pCells = row.data();
    nCount = static_cast<int32_t>(row.size());
}

static SafetyHookMid ScriptKeysHook{};
static SafetyHookMid DrawRowHook{};

// Single player only, multiplayer's scripts have no getKeyBinding.
static void HookScriptKeys()
{
    auto scriptKeys = hook::pattern(szScriptKeysPattern);
    if (scriptKeys.empty())
        return;

    auto localizeMessage = hook::pattern(szLocalizeMessagePattern);
    auto drawRow = hook::pattern(szDrawRowPattern);
    if (!FindGetString() || localizeMessage.empty() || drawRow.empty())
        return LogWarn("Prompts: message drawing not found, script hints keep their keys");

    LocalizeMessageHook = safetyhook::create_inline(localizeMessage.get_first(), LocalizeMessage_Hook);
    DrawRowHook = safetyhook::create_mid(drawRow.get_first(), DrawRow_Hook);
    ScriptKeysHook = safetyhook::create_mid(scriptKeys.get_first(nScriptKeysAnswered), ScriptKeys_Hook);
}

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

            pKeyNames = pattern.get_first();
            KeyBindingHook = safetyhook::create_mid(pKeyNames, KeyBinding_Hook);
            HookScriptKeys();
        };
    }
} Prompts;
