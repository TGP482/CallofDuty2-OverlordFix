module;

#include <common.hxx>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

export module rumble;

import logging;

// The PC release still ships the Xbox 360 rumble files: rumble/<name> gives a length in seconds and a
// range, and a .rmb curve for each motor gives its strength over that time. The code that played them is
// gone. Shots, melee hits and the level scripts play them again here, on the game's clock.

// CG_FireWeapon from its start, the centity on the stack.
static constexpr auto szFireWeaponPattern =
    "83 EC 10 53 55 56 57 8B 7C 24 24 8A 87 A2 00 00 00 84 C0 8D AF A0 00 00 00";
static constexpr ptrdiff_t nSnapshotOperand = 0x5A;
static constexpr ptrdiff_t nTimeOperand = 0x185;
static constexpr ptrdiff_t nWeaponDefsOperand = 0x1C7;

// The server's melee once it hit something: attacker in EBP, the entity hit in EBX.
static constexpr auto szMeleeHitPattern = "8B 83 FC 00 00 00 85 C0 75 11 8B 83 00 01 00 00 85 C0 75 07 68 AE";

// G_Spawn's load of level.gentities.
static constexpr auto szEntitiesPattern = "8B 0D ? ? ? ? 8B F0 69 F6 FC 01 00 00 03 F1";

// The weapon file loader, from its FS_FOpenFileRead call to the read and close.
static constexpr auto szWeaponFilePattern = "6A 00 6A 01 8D 54 24 24 52 8B C7 50 C7 05 ? ? ? ? 01 00 00 00 E8";
static constexpr ptrdiff_t nOpenFileCall = 0x16;
static constexpr ptrdiff_t nReadFileCall = 0x76;
static constexpr ptrdiff_t nCloseFileCall = 0xCB;

// The script function soundexists: it gets its first argument as a string id, then looks the text up.
static constexpr auto szScriptStringPattern =
    "33 C0 E8 ? ? ? ? 85 C0 74 0C 8B 0D ? ? ? ? 8D 7C C1 04 EB 02 33 FF E8 ? ? ? ? F7 D8";
static constexpr ptrdiff_t nGetStringCall = 2;
static constexpr ptrdiff_t nStringsOperand = 13;

// centity_t's entityState: the type first, then the weapon and number. gentity_t starts with one too.
static constexpr ptrdiff_t nCentState = 0xA0;
static constexpr ptrdiff_t nStateNumber = 0x08;
static constexpr ptrdiff_t nStateWeapon = 0x02;
static constexpr uint8_t nTypePlayer = 1;
static constexpr uint8_t nTypeTurret = 8;
static constexpr uint8_t nTypeVehicle = 12;

// snapshot_t: the player's flags and the turret or vehicle he is on.
static constexpr ptrdiff_t nSnapFlags = 0x84;
static constexpr ptrdiff_t nSnapMount = 0x570;
static constexpr uint32_t nOnTurret = 0x300;
static constexpr uint32_t nOnVehicle = 0x20000;

// gentity_t, the player is entity 0. A freed entity has no classname.
static constexpr size_t nEntitySize = 0x1FC;
static constexpr ptrdiff_t nEntityOrigin = 0xDC;
static constexpr ptrdiff_t nEntityClient = 0xFC;
static constexpr ptrdiff_t nEntityClassname = 0x118;

// weaponDef_t
static constexpr ptrdiff_t nWeaponName = 0x00;
static constexpr ptrdiff_t nFireRumble = 0x5FC;
static constexpr ptrdiff_t nMeleeRumble = 0x600;

// The PC weapon files left these two names empty, so they come from the Xbox 360 ones.
struct WeaponRumble
{
    const char* szWeapon;
    const char* szFire;
    const char* szMelee;
};

static constexpr WeaponRumble aWeaponRumbles[] =
{
    { "bar", "bar_fire", "melee_heavy" },
    { "bren", "bren_fire", "melee_heavy" },
    { "colt", "colt_fire", "melee_light" },
    { "enfield", "enfield_fire", "melee_medium" },
    { "enfield_scope", "enfieldsniper_fire", "melee_medium" },
    { "g43", "g43_fire", "melee_medium" },
    { "g43_sniper", "g43sniper_fire", "melee_medium" },
    { "kar98k", "kar98k_fire", "melee_medium" },
    { "kar98k_sniper", "kar98ksniper_fire", "melee_medium" },
    { "luger", "luger_fire", "melee_light" },
    { "m1carbine", "m1carbine_fire", "melee_light" },
    { "m1garand", "m1garand_fire", "melee_medium" },
    { "mosin_nagant", "nagant_fire", "melee_medium" },
    { "mosin_nagant_sniper", "nagantsniper_fire", "melee_medium" },
    { "mp40", "mp40_fire", "melee_light" },
    { "mp44", "mp44_fire", "melee_heavy" },
    { "panzerschreck", "panzerschreck_fire", "melee_heavy" },
    { "pps42", "pps42_fire", "melee_medium" },
    { "ppsh", "ppsh41_fire", "melee_medium" },
    { "springfield", "springfield_fire", "melee_medium" },
    { "sten", "sten_fire", "melee_light" },
    { "svt40", "svt40_fire", "melee_medium" },
    { "thompson", "thompson_fire", "melee_medium" },
    { "thompson_latewar", "thompson_fire", "melee_medium" },
    { "tt30", "tt30_fire", "melee_light" },
    { "webley", "webley_fire", "melee_light" },
    { "30cal_prone", "30cal_fire", "" },
    { "30cal_stand", "30cal_fire", "" },
    { "mg42_bipod_duck", "mg42_fire", "" },
    { "mg42_bipod_prone", "mg42_fire", "" },
    { "mg42_bipod_stand", "mg42_fire", "" },
};

using OpenFile_t = int32_t(__cdecl*)(const char* szPath, int32_t* pHandle, int32_t bUnique, int32_t nUnused);
using ReadFile_t = int32_t(__cdecl*)(void* pBuffer, int32_t nSize, int32_t nHandle);
using CloseFile_t = void(__cdecl*)(int32_t nHandle);

struct EngineState
{
    uint8_t** ppSnapshot;
    int32_t* pTime;
    uint8_t** ppWeaponDefs;
    uint8_t** ppEntities;
    OpenFile_t OpenFile;
    ReadFile_t ReadFile;
    CloseFile_t CloseFile;
    void* pGetString;
    const char** ppStrings;
};

static EngineState game{};

struct CurvePoint
{
    float fTime;
    float fStrength;
};

using Curve = std::vector<CurvePoint>;

struct RumbleFile
{
    Curve left;
    Curve right;
    float fMilliseconds;
    float fRange;
    bool bAnyDistance;
};

struct PlayingRumble
{
    const RumbleFile* pFile;
    int32_t nEntity;
    int32_t nStart;
    bool bLoop;
};

export struct Motors
{
    float fLeft;
    float fRight;
};

// Main thread only, like everything below.
static std::vector<PlayingRumble> playing;

static std::string ReadGameFile(const std::string& path)
{
    int32_t nHandle = 0;
    const auto nSize = game.OpenFile(path.c_str(), &nHandle, 1, 0);
    if (nSize < 0 || !nHandle)
        return {};

    std::string text(nSize, '\0');
    game.ReadFile(text.data(), nSize, nHandle);
    game.CloseFile(nHandle);
    return text;
}

// A header word, the point count, then a time and a strength per point, both 0 to 1.
static Curve LoadCurve(const std::string& name)
{
    std::istringstream text(ReadGameFile("rumble/" + name));
    std::string header;
    size_t nPoints = 0;
    text >> header >> nPoints;

    Curve curve;
    CurvePoint point{};
    while (curve.size() < nPoints && text >> point.fTime >> point.fStrength)
        curve.push_back(point);
    return curve;
}

// The info file is one line of \key\value pairs.
static std::string InfoValue(const std::string& info, const std::string& key)
{
    const auto nKey = info.find("\\" + key + "\\");
    if (nKey == std::string::npos)
        return {};

    const auto nValue = nKey + key.size() + 2;
    return info.substr(nValue, info.find('\\', nValue) - nValue);
}

static float InfoNumber(const std::string& info, const std::string& key)
{
    return std::strtof(InfoValue(info, key).c_str(), nullptr);
}

static RumbleFile LoadRumble(const std::string& name)
{
    const auto info = ReadGameFile("rumble/" + name);

    RumbleFile file{};
    file.fMilliseconds = InfoNumber(info, "duration") * 1000.0f;
    if (file.fMilliseconds <= 0.0f)
    {
        LogWarn("Rumble: no rumble file named {}", name);
        return file;
    }

    file.left = LoadCurve(InfoValue(info, "lowRumbleFile"));
    file.right = LoadCurve(InfoValue(info, "highRumbleFile"));
    file.fRange = InfoNumber(info, "effectiveDistance");
    file.bAnyDistance = InfoNumber(info, "noDistanceFallOff") != 0.0f;
    return file;
}

// Files load on first use and stay. Null when the game has no such file.
static const RumbleFile* FindRumble(const std::string& name)
{
    static std::map<std::string, RumbleFile> files;

    auto [it, bNew] = files.try_emplace(name);
    if (bNew)
        it->second = LoadRumble(name);
    return it->second.fMilliseconds > 0.0f ? &it->second : nullptr;
}

static void PlayRumble(int32_t nEntity, const std::string& name, bool bLoop = false)
{
    if (name.empty())
        return;

    if (const auto* pFile = FindRumble(name))
        playing.push_back({ pFile, nEntity, *game.pTime, bLoop });
}

export void StopAllRumbles()
{
    playing.clear();
}

static float StrengthAt(const Curve& curve, float fTime)
{
    for (size_t i = 1; i < curve.size(); i++)
    {
        const auto& from = curve[i - 1];
        const auto& to = curve[i];
        if (fTime <= to.fTime && from.fTime < to.fTime)
            return std::lerp(from.fStrength, to.fStrength, (fTime - from.fTime) / (to.fTime - from.fTime));
    }
    return 0.0f;
}

static uint8_t* Entity(int32_t nEntity)
{
    return *game.ppEntities + nEntity * nEntitySize;
}

static float Falloff(const PlayingRumble& rumble)
{
    if (rumble.pFile->bAnyDistance)
        return 1.0f;

    const auto* pFrom = reinterpret_cast<const float*>(Entity(rumble.nEntity) + nEntityOrigin);
    const auto* pPlayer = reinterpret_cast<const float*>(Entity(0) + nEntityOrigin);
    const auto fDistance = std::hypot(pFrom[0] - pPlayer[0], pFrom[1] - pPlayer[1]);
    return 1.0f - std::clamp(fDistance / rumble.pFile->fRange, 0.0f, 1.0f);
}

static bool HasRunOut(const PlayingRumble& rumble)
{
    return rumble.nStart + rumble.pFile->fMilliseconds <= *game.pTime;
}

// The clock goes back when a level or save loads. A loop also ends when its entity is gone.
static bool IsFinished(const PlayingRumble& rumble)
{
    if (rumble.nStart > *game.pTime)
        return true;

    if (rumble.bLoop)
        return !*reinterpret_cast<const uint16_t*>(Entity(rumble.nEntity) + nEntityClassname);
    return HasRunOut(rumble);
}

static void UpdatePlaying()
{
    std::erase_if(playing, IsFinished);
    for (auto& rumble : playing)
    {
        if (HasRunOut(rumble))
            rumble.nStart = *game.pTime;
    }
}

// Once a frame. The strongest rumble drives each motor, they do not add up.
export Motors UpdateRumbles()
{
    UpdatePlaying();

    Motors motors{};
    for (const auto& rumble : playing)
    {
        const auto& file = *rumble.pFile;
        const auto fTime = (*game.pTime - rumble.nStart) / file.fMilliseconds;
        const auto fFalloff = Falloff(rumble);
        motors.fLeft = (std::max)(motors.fLeft, StrengthAt(file.left, fTime) * fFalloff);
        motors.fRight = (std::max)(motors.fRight, StrengthAt(file.right, fTime) * fFalloff);
    }
    return motors;
}

// The weapon's own name for the rumble, or the Xbox 360 one where the PC file has none.
static std::string WeaponRumbleName(uint8_t nWeapon, ptrdiff_t nField, const char* WeaponRumble::* pFallback)
{
    const auto* pWeaponDef = game.ppWeaponDefs[nWeapon];
    const auto* szRumble = *reinterpret_cast<const char* const*>(pWeaponDef + nField);
    if (szRumble && *szRumble)
        return szRumble;

    const auto* szWeapon = *reinterpret_cast<const char* const*>(pWeaponDef + nWeaponName);
    for (const auto& weapon : aWeaponRumbles)
    {
        if (!_stricmp(weapon.szWeapon, szWeapon))
            return weapon.*pFallback;
    }
    return {};
}

static bool IsPlayersShot(const uint8_t* pState)
{
    const auto* pSnapshot = *game.ppSnapshot;
    const auto nFlags = *reinterpret_cast<const uint32_t*>(pSnapshot + nSnapFlags);
    const auto nMount = *reinterpret_cast<const int32_t*>(pSnapshot + nSnapMount);
    const auto bMount = nMount == *reinterpret_cast<const uint16_t*>(pState + nStateNumber);

    switch (*pState)
    {
    case nTypePlayer: return true;
    case nTypeTurret: return bMount && (nFlags & nOnTurret);
    case nTypeVehicle: return bMount && (nFlags & nOnVehicle);
    default: return false;
    }
}

static SafetyHookMid FireWeaponHook{};
static SafetyHookMid MeleeHitHook{};

static void FireWeapon_Hook(SafetyHookContext& ctx)
{
    const auto* pState = *reinterpret_cast<uint8_t**>(ctx.esp + 4) + nCentState;
    const auto nWeapon = pState[nStateWeapon];
    if (nWeapon && IsPlayersShot(pState))
        PlayRumble(0, WeaponRumbleName(nWeapon, nFireRumble, &WeaponRumble::szFire));
}

// As on the console, only a hit on the player rumbles, with the attacker's weapon.
static void MeleeHit_Hook(SafetyHookContext& ctx)
{
    const auto bHitPlayer = *reinterpret_cast<const uint32_t*>(ctx.ebx + nEntityClient) != 0;
    const auto nWeapon = *reinterpret_cast<const uint8_t*>(ctx.ebp + nStateWeapon);
    if (bHitPlayer && nWeapon)
        PlayRumble(0, WeaponRumbleName(nWeapon, nMeleeRumble, &WeaponRumble::szMelee));
}

// The first argument of the script call being run.
static std::string ScriptString()
{
    auto* pGetString = game.pGetString;
    uint32_t nString = 0;
    __asm
    {
        xor eax, eax
        call pGetString
        mov nString, eax
    }
    return nString ? *game.ppStrings + nString * 8 + 4 : "";
}

// Script calls pass the entity number in the low word. The PC handlers were empty.
static void __cdecl ScriptPlayRumble(uint32_t nEntity)
{
    PlayRumble(LOWORD(nEntity), ScriptString());
}

static void __cdecl ScriptPlayLoopRumble(uint32_t nEntity)
{
    PlayRumble(LOWORD(nEntity), ScriptString(), true);
}

static void __cdecl ScriptStopRumble(uint32_t nEntity)
{
    const auto* pFile = FindRumble(ScriptString());
    std::erase_if(playing, [=](const PlayingRumble& rumble)
    {
        return rumble.pFile == pFile && rumble.nEntity == LOWORD(nEntity);
    });
}

// The script method table holds a name, its handler and a flag per entry.
static void SetScriptMethod(const std::string& name, void(__cdecl* pHandler)(uint32_t))
{
    auto* pBase = reinterpret_cast<char*>(GetModuleHandleW(nullptr));
    const auto* pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(pBase);
    const auto* pNt = reinterpret_cast<const IMAGE_NT_HEADERS*>(pBase + pDos->e_lfanew);
    const std::string_view image(pBase, pNt->OptionalHeader.SizeOfImage);

    const auto nName = image.find('\0' + name + '\0');
    const auto* szName = pBase + nName + 1;
    const std::string_view pointer(reinterpret_cast<const char*>(&szName), sizeof(szName));
    const auto nEntry = nName == image.npos ? image.npos : image.find(pointer);
    if (nEntry == image.npos)
        return LogWarn("Rumble: script method {} not found", name);

    injector::WriteMemory(pBase + nEntry + sizeof(szName), pHandler, true);
}

template<class T>
static T CallTarget(uint8_t* pCall)
{
    return reinterpret_cast<T>(injector::GetBranchDestination(pCall).as_int());
}

// False when engine code is missing; nothing is hooked then.
export bool InstallRumbles()
{
    auto fireWeapon = hook::pattern(szFireWeaponPattern);
    auto meleeHit = hook::pattern(szMeleeHitPattern);
    auto entities = hook::pattern(szEntitiesPattern);
    auto weaponFile = hook::pattern(szWeaponFilePattern);
    auto scriptString = hook::pattern(szScriptStringPattern);
    if (fireWeapon.empty() || meleeHit.empty() || entities.empty() || weaponFile.empty() || scriptString.empty())
    {
        LogWarn("Rumble: engine code not found, no vibration");
        return false;
    }

    game.ppSnapshot = *fireWeapon.get_first<uint8_t**>(nSnapshotOperand);
    game.pTime = *fireWeapon.get_first<int32_t*>(nTimeOperand);
    game.ppWeaponDefs = *fireWeapon.get_first<uint8_t**>(nWeaponDefsOperand);
    game.ppEntities = *entities.get_first<uint8_t**>(2);
    game.OpenFile = CallTarget<OpenFile_t>(weaponFile.get_first<uint8_t>(nOpenFileCall));
    game.ReadFile = CallTarget<ReadFile_t>(weaponFile.get_first<uint8_t>(nReadFileCall));
    game.CloseFile = CallTarget<CloseFile_t>(weaponFile.get_first<uint8_t>(nCloseFileCall));
    game.pGetString = CallTarget<void*>(scriptString.get_first<uint8_t>(nGetStringCall));
    game.ppStrings = *scriptString.get_first<const char**>(nStringsOperand);

    FireWeaponHook = safetyhook::create_mid(fireWeapon.get_first(), FireWeapon_Hook);
    MeleeHitHook = safetyhook::create_mid(meleeHit.get_first(), MeleeHit_Hook);
    SetScriptMethod("playrumble", ScriptPlayRumble);
    SetScriptMethod("playlooprumble", ScriptPlayLoopRumble);
    SetScriptMethod("stoprumble", ScriptStopRumble);
    return true;
}
