module;

#include <common.hxx>
#include <atomic>
#include <format>

export module cheats;

import common;
import engine;
import logging;

// Debug tools for the F10 panel, single player only: the multiplayer exe has none of these patterns.

// FS_ListFiles(path, extension, behaviour, &count, tag).
static constexpr auto szListFilesPattern = "8B 44 24 14 8B 4C 24 10 8B 54 24 08 50 51 8B 0D ? ? ? ? 6A 00 52 "
    "8B 54 24 14 E8";
static constexpr int32_t nFileTag = 3;

// G_Spawn's load of level.gentities.
static constexpr auto szEntitiesPattern = "8B 0D ? ? ? ? 8B F0 69 F6 FC 01 00 00 03 F1";

// Entity 0 is the player. The god command toggles this bit of its flags.
static constexpr ptrdiff_t nEntityFlags = 0x128;
static constexpr uint32_t nGodMode = 1;

// dec ps->ammoclip[i]: a shot, a thrown grenade and one that goes off in the hand.
static constexpr auto szUseAmmoPattern = "FF 8C ? 18 03 00 00";
static constexpr size_t nUseAmmoSize = 7;
static constexpr size_t nUseAmmoCount = 3;

using ListFiles_t = char**(__cdecl*)(const char* szPath, const char* szExtension, int32_t nBehaviour,
    int32_t* pCount, int32_t nTag);

static ListFiles_t ListFiles = nullptr;
static uint8_t** ppEntities = nullptr;
static std::array<void*, nUseAmmoCount> aUseAmmo{};

static std::vector<std::string> aLevels;
static std::atomic<bool> bLevelsListed = false;
static std::atomic<const std::string*> pPendingLevel = nullptr;

export std::atomic<bool>& Invincibility()
{
    static std::atomic<bool> bOn = false;
    return bOn;
}

export std::atomic<bool>& InfiniteAmmo()
{
    static std::atomic<bool> bOn = false;
    return bOn;
}

// False in multiplayer, and until the first frame has listed the levels.
export bool AreCheatsReady()
{
    return bLevelsListed && CanAddCommand();
}

export const std::vector<std::string>& Levels()
{
    return aLevels;
}

// The panel draws on the render thread, so the main thread picks this up. Takes an entry of Levels().
export void LoadLevel(const std::string& name)
{
    pPendingLevel = &name;
}

// Every .d3dbsp straight under maps. Runs once, so the engine's list is never freed.
static void ListLevels()
{
    int32_t nCount = 0;
    auto** ppFiles = ListFiles("maps", "d3dbsp", 0, &nCount, nFileTag);
    for (int32_t i = 0; i < nCount; i++)
        aLevels.push_back(std::filesystem::path(ppFiles[i]).stem().string());

    std::ranges::sort(aLevels);
    bLevelsListed = true;
}

// Cleared once when turned off, so the console's god command still works.
static void UpdateGodMode()
{
    static bool bApplied = false;
    if (!*ppEntities)
        return;

    const auto bOn = Invincibility().load();
    auto& nFlags = *reinterpret_cast<uint32_t*>(*ppEntities + nEntityFlags);
    if (bOn)
        nFlags |= nGodMode;
    else if (bApplied)
        nFlags &= ~nGodMode;

    bApplied = bOn;
}

static void UpdateAmmo()
{
    static std::array<injector::scoped_nop<nUseAmmoSize>, nUseAmmoCount> aPatches;
    static bool bApplied = false;

    const auto bOn = InfiniteAmmo().load();
    if (bOn == bApplied)
        return;

    for (size_t i = 0; i < nUseAmmoCount; i++)
    {
        if (bOn)
            aPatches[i].make_nop(aUseAmmo[i], nUseAmmoSize);
        else
            aPatches[i].restore();
    }

    bApplied = bOn;
}

static void Update()
{
    if (!bLevelsListed)
        ListLevels();

    UpdateGodMode();
    UpdateAmmo();

    if (const auto* pLevel = pPendingLevel.exchange(nullptr))
        AddCommand(std::format("map {}\n", *pLevel).c_str());
}

static bool FindEngine()
{
    auto listFiles = hook::pattern(szListFilesPattern);
    auto entities = hook::pattern(szEntitiesPattern);
    auto useAmmo = hook::pattern(szUseAmmoPattern);
    if (listFiles.empty() || entities.empty() || useAmmo.size() != nUseAmmoCount)
        return false;

    ListFiles = reinterpret_cast<ListFiles_t>(listFiles.get_first());
    ppEntities = *entities.get_first<uint8_t**>(2);
    for (size_t i = 0; i < nUseAmmoCount; i++)
        aUseAmmo[i] = useAmmo.get(i).get<void>();

    return true;
}

class Cheats
{
public:
    Cheats()
    {
        OverlordFix::onInitEvent() += []()
        {
            if (!FindEngine())
                return LogWarn("Cheats: engine code not found, no debug section");

            OverlordFix::onOverlayEvent() += Update;
        };
    }
} Cheats;
