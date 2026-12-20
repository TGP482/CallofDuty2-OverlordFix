module;

#include <common.hxx>
#include <span>

export module menulimit;

import common;
import logging;

// Single player loads at most 64 menus. Back2Fronts uses all of them, so one more for the settings stopped the
// game. Multiplayer takes 128, and single player now does too, in lists of its own that every reader of the
// stock list uses instead.

// UI display: the loaded menus, then their count.
static constexpr ptrdiff_t nDisplayLoaded = 0x2C;
static constexpr ptrdiff_t nDisplayLoadedCount = 0x12C;

static constexpr size_t nMaxMenus = 128;

// The UI's display and the HUD's.
struct MenuList
{
    uintptr_t nDisplay;
    uint8_t* aMenus[nMaxMenus];
};

static MenuList aLists[2]{};
static bool bMoved = false;

// A display gets a list the first time it is asked for.
static uint8_t** Menus(uintptr_t nDisplay)
{
    for (auto& list : aLists)
    {
        if (!list.nDisplay)
            list.nDisplay = nDisplay;
        if (list.nDisplay == nDisplay)
            return list.aMenus;
    }
    return reinterpret_cast<uint8_t**>(nDisplay + nDisplayLoaded);
}

export std::span<uint8_t*> LoadedMenus(uint8_t* pDisplay)
{
    const auto nDisplay = reinterpret_cast<uintptr_t>(pDisplay);
    const auto nCount = *reinterpret_cast<int32_t*>(pDisplay + nDisplayLoadedCount);
    auto* pMenus = bMoved ? Menus(nDisplay) : reinterpret_cast<uint8_t**>(nDisplay + nDisplayLoaded);
    return { pMenus, static_cast<size_t>(nCount) };
}

// UI_AddMenu and its copy in the menu file loader: cmp menuCount, 64 then jl.
static constexpr auto szLimitPattern = "83 BE 2C 01 00 00 40 7C";
static constexpr ptrdiff_t nLimitValue = 6;
static constexpr ptrdiff_t nLimitJump = 7;
static constexpr uint8_t nNewLimit = nMaxMenus - 1;
static constexpr uint8_t nJumpIfLessOrEqual = 0x7E;

// The stores of both, display in ESI: UI_AddMenu's menu in ECX at index EAX, the loader's in EBP at index ECX.
static constexpr auto szAddStorePattern = "89 4C 86 2C FF 86 2C 01 00 00";
static constexpr auto szLoadStorePattern = "89 6C 8E 2C FF 86 2C 01 00 00";

// Menus_FindByName, display in EBP: the walk starts at the jump past its LEA, and the find returns at index ESI.
static constexpr auto szFindWalkPattern = "8D 7D 2C EB";
static constexpr ptrdiff_t nFindWalk = 3;
static constexpr auto szFindReturnPattern = "8B 44 B5 2C 5F 5E 5D 5B C3";
static constexpr ptrdiff_t nFindReturn = 4;

// A walk calling a function for each menu, display in ESI and index in EDI. The menu goes in EAX.
static constexpr auto szEachCallPattern = "8D 5E 2C 8B 03 E8";
static constexpr ptrdiff_t nEachCall = 5;

// Walks counting fullscreen menus (EAX) and drawing them (EDX), display in EBP.
static constexpr auto szCountWalkPattern = "8D 45 2C BE 04 40 00 00";
static constexpr auto szPaintWalkPattern = "8D 55 2C 89 54 24 14";
static constexpr ptrdiff_t nWalkStart = 3;

// Three walks over the UI's own display by its address, the menu read at +3.
static constexpr auto szDirectReadPattern = "8B 04 BD ? ? ? ? BE ? ? ? ? E8";
static constexpr ptrdiff_t nDirectRead = 3;
static constexpr size_t nDirectReads = 3;

using Callback = void (*)(SafetyHookContext& ctx);

struct Hook
{
    const char* szPattern;
    ptrdiff_t nOffset;
    Callback callback;
};

// The stock stores still run after the first two, so they are sent to slot 0 of the stock list, which nothing
// reads any more.
static constexpr Hook aHooks[]
{
    { szAddStorePattern, 0, [](SafetyHookContext& ctx)
    {
        Menus(ctx.esi)[ctx.eax] = reinterpret_cast<uint8_t*>(ctx.ecx);
        ctx.eax = 0;
    } },
    { szLoadStorePattern, 0, [](SafetyHookContext& ctx)
    {
        Menus(ctx.esi)[ctx.ecx] = reinterpret_cast<uint8_t*>(ctx.ebp);
        ctx.ecx = 0;
    } },
    { szFindWalkPattern, nFindWalk, [](SafetyHookContext& ctx)
    {
        ctx.edi = reinterpret_cast<uintptr_t>(Menus(ctx.ebp));
    } },
    { szFindReturnPattern, nFindReturn, [](SafetyHookContext& ctx)
    {
        ctx.eax = reinterpret_cast<uintptr_t>(Menus(ctx.ebp)[ctx.esi]);
    } },
    { szEachCallPattern, nEachCall, [](SafetyHookContext& ctx)
    {
        ctx.eax = reinterpret_cast<uintptr_t>(Menus(ctx.esi)[ctx.edi]);
    } },
    { szCountWalkPattern, nWalkStart, [](SafetyHookContext& ctx)
    {
        ctx.eax = reinterpret_cast<uintptr_t>(Menus(ctx.ebp));
    } },
    { szPaintWalkPattern, nWalkStart, [](SafetyHookContext& ctx)
    {
        ctx.edx = reinterpret_cast<uintptr_t>(Menus(ctx.ebp));
    } },
};

static std::vector<SafetyHookMid> Hooks{};

// All or nothing: a reader left on the stock list would miss every menu past the 64th.
static void RaiseLimit()
{
    auto limits = hook::pattern(szLimitPattern);
    auto directReads = hook::pattern(szDirectReadPattern);
    if (limits.size() != 2 || directReads.size() != nDirectReads)
        return LogWarn("MenuLimit: menu list not found, single player keeps 64 menus");

    std::vector<uint8_t*> hookAddresses;
    for (const auto& entry : aHooks)
    {
        auto pattern = hook::pattern(entry.szPattern);
        if (pattern.size() != 1)
            return LogWarn("MenuLimit: {} not found, single player keeps 64 menus", entry.szPattern);
        hookAddresses.push_back(pattern.get_first<uint8_t>(entry.nOffset));
    }

    auto* pFirstRead = directReads.get(0).get<uint8_t>(nDirectRead);
    const auto nUiDisplay = *reinterpret_cast<uintptr_t*>(pFirstRead) - nDisplayLoaded;
    auto* pUiMenus = Menus(nUiDisplay);
    for (size_t i = 0; i < nDirectReads; i++)
        injector::WriteMemory(directReads.get(i).get<void>(nDirectRead), pUiMenus, true);

    for (size_t i = 0; i < std::size(aHooks); i++)
        Hooks.push_back(safetyhook::create_mid(hookAddresses[i], aHooks[i].callback));

    for (size_t i = 0; i < 2; i++)
    {
        injector::WriteMemory<uint8_t>(limits.get(i).get<void>(nLimitValue), nNewLimit, true);
        injector::WriteMemory<uint8_t>(limits.get(i).get<void>(nLimitJump), nJumpIfLessOrEqual, true);
    }

    bMoved = true;
}

class MenuLimit
{
public:
    MenuLimit()
    {
        OverlordFix::onInitEvent() += []()
        {
            RaiseLimit();
        };
    }
} MenuLimit;
