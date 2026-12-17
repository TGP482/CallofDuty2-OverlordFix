module;

#include <common.hxx>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

export module objectiveglow;

import common;
import engine;
import logging;
import settings;

// Objective props (weapons to pick up, explosives, radios) use their own "_obj" materials on the objective
// techset, a pulsing gold shader. Each one has a plain material of the same name without the suffix. Both
// are loaded, and with the glow off the objective material takes the plain one's drawing fields, so the
// prop draws lit like the rest of the level. Its own fields are kept to put back.

// Material_Register from its start: the name in EAX, the image track on the stack.
static constexpr auto szRegisterPattern = "83 EC 08 53 8B D8 8D 44 24 07 50 8D 4C 24 0C 51 E8";

// Material_Register's hash table read, the table at +8.
static constexpr auto szRegistryPattern = "0F B7 54 24 08 8B 04 95";
static constexpr ptrdiff_t nRegistryOperand = 8;

// Material_LoadRaw's calls through the exe's FS_FOpenFileRead and FS_FCloseFile.
static constexpr auto szOpenFilePattern = "FF 15 ? ? ? ? 8B F0 83 C4 14 85 F6 7D";
static constexpr ptrdiff_t nOpenFileOperand = 2;

// From the handle's load on: the call alone also matches relocated addresses.
static constexpr auto szCloseFilePattern = "8B 54 24 08 52 FF 15 ? ? ? ? 53 68";
static constexpr ptrdiff_t nCloseFileOperand = 7;

// Material: the hash table slot at +8, then from +0x0C to +0x44 how it draws (sort and state bits,
// techset, texture and constant counts and tables).
static constexpr ptrdiff_t nMaterialHashSlot = 0x08;
static constexpr ptrdiff_t nMaterialDrawStart = 0x0C;
static constexpr size_t nMaterialDrawSize = 0x44 - 0x0C;

static constexpr std::string_view svObjectiveSuffix = "_obj";

struct PlainName
{
    std::string_view objective;
    const char* szPlain;
};

// Stock names without a matching plain one. The last two are overlays on the cable, and nodraw hides them.
static constexpr std::array plainNames =
{
    PlainName{ "mtl_german_nrmndy_chrcters_mq_obj", "mtl_german_nrmndy_chrcters_mqn" },
    PlainName{ "objective_base_obj", "nodraw" },
    PlainName{ "objective_base_blend", "nodraw" },
};

using OpenFile_t = int32_t(__cdecl*)(const char* szPath, int32_t* pHandle, int32_t bUnique);
using CloseFile_t = void(__cdecl*)(int32_t nHandle);

struct ObjectiveMaterial
{
    uint8_t* pObjective;
    uint8_t* pPlain;
    uint16_t nObjectiveSlot;
    uint16_t nPlainSlot;
    std::array<uint8_t, nMaterialDrawSize> original;
};

struct RendererState
{
    void* pRegister;
    uint8_t** ppRegistry;
    OpenFile_t* ppOpenFile;
    CloseFile_t* ppCloseFile;
};

static RendererState renderer{};
static std::atomic<bool> bObjectiveGlow = true;
static bool bGlowApplied = true;
static bool bRegistering = false;

// Loads on the main thread, swaps on the render thread.
static std::mutex mutexMaterials;
static std::vector<ObjectiveMaterial> materials;

// Empty when the material is not an objective one.
static std::string FindPlainName(std::string_view name)
{
    for (const auto& entry : plainNames)
    {
        if (entry.objective == name)
            return entry.szPlain;
    }

    if (!name.ends_with(svObjectiveSuffix))
        return {};
    return std::string(name.substr(0, name.size() - svObjectiveSuffix.size()));
}

static bool MaterialExists(const std::string& name)
{
    const auto path = "materials/" + name;
    int32_t nHandle = 0;
    if ((*renderer.ppOpenFile)(path.c_str(), &nHandle, 1) < 0)
        return false;

    (*renderer.ppCloseFile)(nHandle);
    return true;
}

static uint8_t* RegisterMaterial(const char* szName, int32_t nImageTrack)
{
    auto* pFunction = renderer.pRegister;
    uint8_t* pMaterial = nullptr;
    __asm
    {
        push nImageTrack
        mov eax, szName
        call pFunction
        add esp, 4
        mov pMaterial, eax
    }
    return pMaterial;
}

static uint16_t HashSlot(const uint8_t* pMaterial)
{
    return *reinterpret_cast<const uint16_t*>(pMaterial + nMaterialHashSlot);
}

// The slots are kept from load time, so a level change or renderer restart is seen without reading freed memory.
static bool IsLoaded(const ObjectiveMaterial& material)
{
    const auto bObjective = renderer.ppRegistry[material.nObjectiveSlot] == material.pObjective;
    return bObjective && renderer.ppRegistry[material.nPlainSlot] == material.pPlain;
}

static void ApplyGlow(const ObjectiveMaterial& material, bool bGlow)
{
    const auto* pSource = bGlow ? material.original.data() : material.pPlain + nMaterialDrawStart;
    std::memcpy(material.pObjective + nMaterialDrawStart, pSource, nMaterialDrawSize);
}

static void Track(uint8_t* pObjective, uint8_t* pPlain)
{
    std::scoped_lock lock(mutexMaterials);
    std::erase_if(materials, [](const ObjectiveMaterial& material) { return !IsLoaded(material); });

    for (const auto& material : materials)
    {
        if (material.pObjective == pObjective)
            return;
    }

    ObjectiveMaterial material{ pObjective, pPlain, HashSlot(pObjective), HashSlot(pPlain) };
    std::memcpy(material.original.data(), pObjective + nMaterialDrawStart, nMaterialDrawSize);
    ApplyGlow(material, bGlowApplied);
    materials.push_back(material);
}

static void Register_Hook(SafetyHookContext& ctx)
{
    if (bRegistering)
        return;

    const std::string_view name(reinterpret_cast<const char*>(ctx.eax));
    const auto plain = FindPlainName(name);
    if (plain.empty() || !MaterialExists(plain))
        return;

    // Registering both here loads them; the hooked call then finds the objective one already loaded.
    const auto nImageTrack = *reinterpret_cast<int32_t*>(ctx.esp + 4);
    bRegistering = true;
    auto* pObjective = RegisterMaterial(name.data(), nImageTrack);
    auto* pPlain = RegisterMaterial(plain.c_str(), nImageTrack);
    bRegistering = false;

    if (pObjective && pPlain && pObjective != pPlain)
        Track(pObjective, pPlain);
}

static void UpdateGlow()
{
    const bool bGlow = bObjectiveGlow;
    if (bGlow == bGlowApplied)
        return;

    std::scoped_lock lock(mutexMaterials);
    bGlowApplied = bGlow;
    for (const auto& material : materials)
    {
        if (IsLoaded(material))
            ApplyGlow(material, bGlow);
    }
}

static void HookRenderer()
{
    {
        std::scoped_lock lock(mutexMaterials);
        materials.clear();
    }

    auto registerMaterial = hook::module_pattern(hRenderer, szRegisterPattern);
    auto registry = hook::module_pattern(hRenderer, szRegistryPattern);
    auto openFile = hook::module_pattern(hRenderer, szOpenFilePattern);
    auto closeFile = hook::module_pattern(hRenderer, szCloseFilePattern);
    if (registerMaterial.empty() || registry.empty() || openFile.empty() || closeFile.empty())
        return LogWarn("ObjectiveGlow: Material_Register not found");

    renderer.pRegister = registerMaterial.get_first();
    renderer.ppRegistry = *registry.get_first<uint8_t**>(nRegistryOperand);
    renderer.ppOpenFile = *openFile.get_first<OpenFile_t*>(nOpenFileOperand);
    renderer.ppCloseFile = *closeFile.get_first<CloseFile_t*>(nCloseFileOperand);

    // Leaked on purpose, like every renderer hook: the dll can unload under it.
    new SafetyHookMid(safetyhook::create_mid(registerMaterial.get_first(), Register_Hook));
}

class ObjectiveGlow
{
public:
    ObjectiveGlow()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindBool(bObjectiveGlow, PREF_OBJECTIVEGLOW);
            bGlowApplied = bObjectiveGlow;
        };

        OverlordFix::onRendererLoadEvent() += []()
        {
            HookRenderer();
        };

        OverlordFix::onPresentEvent() += []()
        {
            UpdateGlow();
        };
    }
} ObjectiveGlow;
