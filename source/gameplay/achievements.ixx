module;

#include <common.hxx>
#include <deque>
#include <span>

export module achievements;

import achievementlist;
import common;
import engine;
import logging;

// The Xbox 360 version's single player achievements. The PC's mission scripts still award them by name, but
// the giveAchievement they call was left empty. Each player profile keeps its own.

// The lookup of a script's built in function, at the walk over the engine's table of them.
static constexpr auto szFunctionTablePattern = "8B B7 ? ? ? ? 8B C2 8A 18 8A CB 3A 1E 75 1C";
static constexpr ptrdiff_t nTableOperand = 0x02;
static constexpr ptrdiff_t nTableBytesOperand = 0x3B;

// Scr_GetString behind the end of the function before it, as another one shares its code: the index of the
// parameter in EAX, the text back in EAX.
static constexpr auto szGetStringPattern =
    "59 C3 CC CC CC CC CC CC E8 ? ? ? ? 85 C0 74 0B 8B 0D ? ? ? ? 8D 44 C1 04 C3";
static constexpr ptrdiff_t nGetString = 8;

struct ScriptFunction
{
    const char* szName;         // 0x00
    void(__cdecl* pFunction)(); // 0x04
    int32_t nType;              // 0x08
};

static_assert(sizeof(ScriptFunction) == 0x0C);

static std::string profile;
static std::deque<const Achievement*> unlockedQueue;
static void* pGetString = nullptr;

// Next to the settings, with a section for each profile.
static std::string FilePath()
{
    auto path = CIniReader("").GetIniPath();
    return path.replace_extension("achievements.ini").string();
}

// The player can switch profile at any time in the main menu.
static void EnsureProfileLoaded()
{
    const auto active = StringDvarText("com_playerProfile");
    if (active == profile)
        return;

    profile = active;
    const auto file = FilePath();
    for (auto& achievement : AchievementList())
        achievement.bUnlocked = GetPrivateProfileIntA(profile.c_str(), achievement.szId, 0, file.c_str()) != 0;
}

export std::span<const Achievement> Achievements()
{
    EnsureProfileLoaded();
    return AchievementList();
}

// Those of the active profile only.
export void ResetAchievements()
{
    EnsureProfileLoaded();
    for (auto& achievement : AchievementList())
        achievement.bUnlocked = false;

    unlockedQueue.clear();
    // No key and no value deletes the whole section.
    WritePrivateProfileStringA(profile.c_str(), nullptr, nullptr, FilePath().c_str());
}

// The oldest unlock not handed out yet, or null. Main thread only.
export const Achievement* TakeUnlocked()
{
    if (unlockedQueue.empty())
        return nullptr;

    const auto* pAchievement = unlockedQueue.front();
    unlockedQueue.pop_front();
    return pAchievement;
}

static const char* ScriptString(int32_t nIndex)
{
    auto* pFunction = pGetString;
    const char* szText = nullptr;
    __asm
    {
        mov eax, nIndex
        call pFunction
        mov szText, eax
    }
    return szText;
}

// The scripts award again on every replay of a mission and every load of its last save, so only the first counts.
static void __cdecl GiveAchievement()
{
    const auto* szId = ScriptString(0);
    if (!szId)
        return;

    const auto IsNamed = [szId](const Achievement& achievement) { return _stricmp(achievement.szId, szId) == 0; };
    const auto achievements = AchievementList();
    const auto it = std::ranges::find_if(achievements, IsNamed);
    if (it == achievements.end())
        return LogWarn("Achievements: {} is not known", szId);

    EnsureProfileLoaded();
    if (it->bUnlocked)
        return;

    it->bUnlocked = true;
    unlockedQueue.push_back(&*it);

    const auto file = FilePath();
    if (!WritePrivateProfileStringA(profile.c_str(), it->szId, "1", file.c_str()))
        LogWarn("Achievements: {} could not be written", file);
}

// Null in multiplayer, which has no such function.
static ScriptFunction* FindGiveAchievement()
{
    auto pattern = hook::pattern(szFunctionTablePattern);
    if (pattern.empty())
        return nullptr;

    auto* pTable = *pattern.get_first<ScriptFunction*>(nTableOperand);
    const auto nCount = *pattern.get_first<uint32_t>(nTableBytesOperand) / sizeof(ScriptFunction);
    for (auto& function : std::span(pTable, nCount))
    {
        if (strcmp(function.szName, "giveachievement") == 0)
            return &function;
    }
    return nullptr;
}

class AchievementAwards
{
public:
    AchievementAwards()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto getString = hook::pattern(szGetStringPattern);
            auto* pGive = FindGiveAchievement();
            if (getString.empty() || !pGive)
                return LogWarn("Achievements: giveAchievement not found");

            pGetString = getString.get_first(nGetString);
            injector::WriteMemory(&pGive->pFunction, &GiveAchievement, true);
        };
    }
} AchievementAwards;
