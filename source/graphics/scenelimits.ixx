module;

#include <common.hxx>
#include <bit>
#include <format>
#include <sstream>

export module scenelimits;

import common;
import engine;
import logging;

// The renderer draws up to 2046 models a frame and drops the rest, so a high Draw Distance loses nearby props.
// Bigger arrays replace its own, and its sort key gives model numbers 16 bits instead of 12.

struct Swap
{
    uint32_t nOld;
    uint32_t nNew;
};

static constexpr Swap ModelLimit{ 0x7FE, 13000 };
static constexpr Swap MaterialLimit{ 0x1000, 0x10000 };
static constexpr Swap SurfaceBytesLimit{ 0x20000, 0x170000 };
static constexpr Swap SkinnedBytesLimit{ 0xA00000, 0x2000000 };

// Model numbers with a meaning of their own, moved to the top of the 16 bits.
static constexpr Swap WorldModel{ 0x7FE, 0xF7FE };
static constexpr Swap CachedModel{ 0x7FF, 0xF7FF };
static constexpr Swap WorldSort{ 0x800, 0xF800 };

// The renderer keeps two copies of its frame data, one to build and one to draw.
static constexpr uint32_t nFrameDataSize = 0x17802C;
static constexpr uint32_t nModelsOffset = 0xA0010;
static constexpr uint32_t nSurfacesOffset = 0x8000C;

static constexpr uint32_t nModelSize = 0x74;
static constexpr uint32_t nModelInfoSize = 0x34;
static constexpr uint32_t nModelLightSize = 0x68;

static_assert(ModelLimit.nNew * nModelSize <= nFrameDataSize);
static_assert(SurfaceBytesLimit.nNew <= nFrameDataSize);

// Spaced like the frame data, so one new offset reaches both copies.
alignas(16) static uint8_t aModels[2 * nFrameDataSize];
alignas(16) static uint8_t aSurfaces[2 * nFrameDataSize];

alignas(16) static uint8_t aModelInfo[ModelLimit.nNew * nModelInfoSize];
alignas(16) static uint8_t aModelLight[ModelLimit.nNew * nModelLightSize];
alignas(16) static uint32_t aMaterials[MaterialLimit.nNew];

struct Edit
{
    std::string find;
    std::string replace;
    size_t nCount;
};

static std::string Hex(uint32_t nValue)
{
    const auto b = std::bit_cast<std::array<uint8_t, 4>>(nValue);
    return std::format("{:02X} {:02X} {:02X} {:02X}", b[0], b[1], b[2], b[3]);
}

static Edit SwapValue(const std::string& before, Swap value, const std::string& after, size_t nCount)
{
    const auto find = before + " " + Hex(value.nOld) + " " + after;
    const auto replace = before + " " + Hex(value.nNew) + " " + after;
    return { find, replace, nCount };
}

static Edit MoveArray(uint32_t nOld, const void* pNew, size_t nCount)
{
    return SwapValue("", { nOld, reinterpret_cast<uint32_t>(pNew) }, "", nCount);
}

static uint32_t Operand(const char* szPattern, ptrdiff_t nOffset)
{
    auto pattern = hook::module_pattern(hRenderer, szPattern);
    return pattern.size() == 1 ? *pattern.get_first<uint32_t>(nOffset) : 0;
}

static void AddKeyEdits(std::vector<Edit>& edits)
{
    // Packing normal keys, then effect keys. The surface type made room, it is also stored in the surface.
    edits.push_back({ "C1 E7 05 03 FE C1 E7 0C 03 FB C1 E7 04 03 CF",
                      "C1 E7 05 03 FE C1 E7 10 03 FB C1 E7 00 8B CF", 1 });
    edits.push_back({ "81 C3 00 F0 FF FF C1 E3 0A 03 DF C1 E3 05 03 DE C1 E3 04 03 CB",
                      "81 C3 00 00 FF FF C1 E3 0A 03 DF C1 E3 05 03 DE C1 E3 00 8B CB", 1 });
    edits.push_back(SwapValue("81 C1", WorldSort, "52 E8", 5));
    edits.push_back(SwapValue("B9", CachedModel, "74 02 8B CA", 1));

    // Unpacking the model number, in EAX and in EBP.
    edits.push_back({ "C1 E8 13 EB 03 C1 E8 04 25 FF 0F 00 00 3D 00 08 00 00 7C 05 B8 FE 07 00 00",
                      "C1 E8 0F EB 03 C1 E8 00 25 FF FF 00 00 3D 00 F8 00 00 7C 05 B8 FE F7 00 00", 4 });
    edits.push_back({ "C1 ED 13 EB 03 C1 ED 04 81 E5 FF 0F 00 00 81 FD 00 08 00 00 7C 05 BD FE 07 00 00",
                      "C1 ED 0F EB 03 C1 ED 00 81 E5 FF FF 00 00 81 FD 00 F8 00 00 7C 05 BD FE F7 00 00", 1 });

    // Unpacking the material and the lightmap.
    edits.push_back({ "C1 E9 09 EB 03 C1 E9 15 81 E1", "C1 E9 05 EB 03 C1 E9 15 81 E1", 2 });
    edits.push_back({ "C1 E8 04 EB 03 C1 E8 10 83 E0 1F", "C1 E8 00 EB 03 C1 E8 10 83 E0 1F", 1 });

    // Checks for the world and for cached props.
    edits.push_back(SwapValue("3D", WorldModel, "7D 5D", 1));
    edits.push_back(SwapValue("3D", WorldModel, "7C 04", 1));
    edits.push_back(SwapValue("81 F9", WorldModel, "75 07", 1));
    edits.push_back(SwapValue("81 F9", WorldModel, "7D 20", 1));
    edits.push_back(SwapValue("81 F9", CachedModel, "75 07", 1));
    edits.push_back(SwapValue("81 F9", CachedModel, "74 23", 1));
    edits.push_back(SwapValue("C7 44 24 18", WorldModel, "", 1));
    edits.push_back(SwapValue("81 FD", WorldModel, "74", 2));
    edits.push_back(SwapValue("81 FD", CachedModel, "", 2));

    // Cached props went past the model array here, the jump now skips them like the world.
    edits.push_back({ "81 FD FE 07 00 00 75 1B", "81 FD FE F7 00 00 7C 1B", 1 });
}

static void AddArrayEdits(std::vector<Edit>& edits)
{
    const auto nFrameData = Operand("69 C0 2C 80 17 00 05", 7);
    const auto nModelInfo = Operand("81 C2 ? ? ? ? 33 C0 B9 0D 00 00 00", 2);
    const auto nModelLight = Operand("6B D2 68 81 C2", 5);
    const auto nMaterialCount = Operand("81 FA 00 10 00 00 76 ? A1 ? ? ? ? 8B 0D ? ? ? ? C7 05", 21);
    const auto nMaterials = nMaterialCount + 4;

    edits.push_back(MoveArray(nModelsOffset, aModels - nFrameData, 5));
    edits.push_back(MoveArray(nSurfacesOffset, aSurfaces - nFrameData, 2));
    edits.push_back(MoveArray(nMaterials, aMaterials, 2));
    edits.push_back(MoveArray(nModelLight, aModelLight, 1));

    // Two of the info fields are also addressed directly.
    edits.push_back(MoveArray(nModelInfo, aModelInfo, 17));
    edits.push_back(MoveArray(nModelInfo + 0x04, aModelInfo + 0x04, 1));
    edits.push_back(MoveArray(nModelInfo + 0x14, aModelInfo + 0x14, 2));

    edits.push_back(SwapValue("3D", ModelLimit, "73", 1));
    edits.push_back(SwapValue("81 F9", ModelLimit, "73", 1));

    // Rain, smoke and other effects are added after the world, behind a check of their own.
    edits.push_back(SwapValue("81 B8 0C 00 0A 00", ModelLimit, "72", 1));

    edits.push_back(SwapValue("81 FA", MaterialLimit, "76", 1));
    edits.push_back(SwapValue("81 F9", MaterialLimit, "76", 1));
    edits.push_back(SwapValue(Hex(nMaterialCount), MaterialLimit, "", 2));
    edits.push_back(SwapValue("81 F9", SurfaceBytesLimit, "76", 2));
    edits.push_back(SwapValue("C7 80 08 00 08 00", SurfaceBytesLimit, "", 2));
    edits.push_back(SwapValue("68", SkinnedBytesLimit, "FF 15", 2));
    edits.push_back(SwapValue("81 FF", SkinnedBytesLimit, "7E", 2));
}

static std::vector<uint8_t> ParseBytes(const std::string& text)
{
    std::istringstream stream(text);
    std::vector<uint8_t> bytes;
    uint32_t nByte = 0;
    while (stream >> std::hex >> nByte)
        bytes.push_back(static_cast<uint8_t>(nByte));
    return bytes;
}

static void RaiseLimits()
{
    std::vector<Edit> edits;
    AddKeyEdits(edits);
    AddArrayEdits(edits);

    // All or nothing: the game crashes with only some of these in place.
    std::vector<std::pair<void*, std::vector<uint8_t>>> writes;
    for (const auto& edit : edits)
    {
        auto pattern = hook::module_pattern(hRenderer, edit.find);
        if (pattern.size() != edit.nCount)
            return LogWarn("SceneLimits: {} of {} found for {}", pattern.size(), edit.nCount, edit.find);

        for (size_t i = 0; i < edit.nCount; ++i)
            writes.emplace_back(pattern.get(i).get<void>(), ParseBytes(edit.replace));
    }

    for (auto& [pAddress, bytes] : writes)
        injector::WriteMemoryRaw(pAddress, bytes.data(), bytes.size(), true);

    LogInfo("SceneLimits: {} models a frame", ModelLimit.nNew);
}

class SceneLimits
{
public:
    SceneLimits()
    {
        // A fresh renderer on every vid_restart.
        OverlordFix::onRendererLoadEvent() += []()
        {
            RaiseLimits();
        };
    }
} SceneLimits;
