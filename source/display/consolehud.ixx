module;

#include <common.hxx>
#include <cstring>

export module consolehud;

import common;
import engine;
import logging;
import settings;

// The Xbox 360 HUD values CG_RegisterDvars sets in the xex (0x8244C588) where the PC's differ: a
// larger compass and bigger subtitles placed further in, with the objective list wrapped to suit.
// config.cfg saves them, so turning it off puts back the PC value wherever the 360 one is still set.
struct HudValue
{
    const char* szName;
    float fConsole;
    float fStock;
    bool bFloat;
};

static constexpr HudValue aHudValues[] =
{
    { "cg_hudCompassSize",                  1.36f,  1.0f,   true  },
    { "cg_subtitleWidthStandard",           47.0f,  80.0f,  false },
    { "cg_subtitleWidthWidescreen",         72.0f,  80.0f,  false },
    { "cg_subtitlePosX",                    138.0f, 120.0f, false },
    { "cg_subtitlePosY",                    370.0f, 400.0f, false },
    { "cg_subtitleCharHeight",              16.0f,  12.0f,  false },
    { "cg_objectiveListWrapCountStandard",  325.0f, 600.0f, false },
};

// Wide enough to take the 1.365 compass older versions saved.
static constexpr float fSameValue = 0.01f;

static float Read(const Dvar* pDvar, const HudValue& value)
{
    return value.bFloat ? pDvar->fValue : static_cast<float>(pDvar->nValue);
}

static void Write(Dvar* pDvar, const HudValue& value, float fValue)
{
    if (value.bFloat)
        pDvar->fValue = fValue;
    else
        pDvar->nValue = static_cast<int32_t>(fValue);
}

// CL_InitRenderer (0x40D210) places the HUD with a safe area of 1, and CL_UpdateScreenPlacement only reads
// safeArea_horizontal and safeArea_vertical once they are marked modified. The 360 keeps its 0.85 inset.
static constexpr float fConsoleSafeArea = 0.85f;
static constexpr float fStockSafeArea = 1.0f;

static void ApplySafeArea(bool bConsole)
{
    static bool bApplied = false;
    if (!bConsole && !bApplied)
        return;

    for (const auto* szName : { "safeArea_horizontal", "safeArea_vertical" })
    {
        if (auto* pDvar = FindDvar(szName))
        {
            pDvar->fValue = bConsole ? fConsoleSafeArea : fStockSafeArea;
            pDvar->bModified = true;
        }
    }

    bApplied = bConsole;
}

// The message window draws push a 12 pixel line where the 360 passes 20: game messages such as
// "Game Saved", the minicon and the console notify lines. The size byte is read every frame.
static constexpr const char* aFontSizePatterns[] =
{
    "6A 01 6A 07 6A 0C 05 A0 06 00 00",
    "6A 01 6A 01 6A 0C 51 05 98 14 00 00",
    "6A 01 6A 01 6A 0C 52 50 8B 44 24 28 E8",
};
static constexpr ptrdiff_t nFontSizeOperand = 5;
static constexpr uint8_t nConsoleFontSize = 20;
static constexpr uint8_t nStockFontSize = 12;

static uint8_t* aFontSizes[std::size(aFontSizePatterns)] = {};

static void FindFontSizes()
{
    for (size_t i = 0; i < std::size(aFontSizePatterns); i++)
    {
        auto pattern = hook::pattern(aFontSizePatterns[i]);
        if (pattern.empty())
            LogWarn("ConsoleHud: message font size {} not found", i);
        else
            aFontSizes[i] = pattern.get_first<uint8_t>(nFontSizeOperand);
    }
}

static void ApplyFontSizes(bool bConsole)
{
    for (auto* pSize : aFontSizes)
    {
        if (pSize)
            injector::WriteMemory<uint8_t>(pSize, bConsole ? nConsoleFontSize : nStockFontSize, true);
    }
}

// The name and weapon of the friendly under the crosshair: larger on the 360, with the weapon lower to fit.
static constexpr auto szFriendNamePattern = "68 AB AA AA 3E 68 00 00 00 C0 68 00 00 C8 41";
static constexpr auto szFriendWeaponPattern = "68 AB AA AA 3E 68 00 00 90 41 68 00 00 C8 41";
static constexpr ptrdiff_t nFriendScaleOperand = 1;
static constexpr ptrdiff_t nFriendYOperand = 6;
static constexpr float fConsoleFriendScale = 0.375f;
static constexpr float fStockFriendScale = 1.0f / 3.0f;
static constexpr float fConsoleFriendWeaponY = 20.0f;
static constexpr float fStockFriendWeaponY = 18.0f;

static uint8_t* pFriendName = nullptr;
static uint8_t* pFriendWeapon = nullptr;

static void FindFriendText()
{
    auto name = hook::pattern(szFriendNamePattern);
    auto weapon = hook::pattern(szFriendWeaponPattern);
    if (name.empty() || weapon.empty())
        return LogWarn("ConsoleHud: friendly name text not found, it stays the PC size");

    pFriendName = name.get_first<uint8_t>();
    pFriendWeapon = weapon.get_first<uint8_t>();
}

static void ApplyFriendText(bool bConsole)
{
    if (!pFriendName)
        return;

    const auto fScale = bConsole ? fConsoleFriendScale : fStockFriendScale;
    const auto fWeaponY = bConsole ? fConsoleFriendWeaponY : fStockFriendWeaponY;
    injector::WriteMemory<float>(pFriendName + nFriendScaleOperand, fScale, true);
    injector::WriteMemory<float>(pFriendWeapon + nFriendScaleOperand, fScale, true);
    injector::WriteMemory<float>(pFriendWeapon + nFriendYOperand, fWeaponY, true);
}

static void ApplyHud()
{
    const auto bConsole = OverlordFixSettings.GetInt(PREF_CONSOLEHUD) != 0;

    for (const auto& value : aHudValues)
    {
        auto* pDvar = FindDvar(value.szName);
        if (!pDvar)
            continue;

        if (bConsole)
            Write(pDvar, value, value.fConsole);
        else if (std::abs(Read(pDvar, value) - value.fConsole) < fSameValue)
            Write(pDvar, value, value.fStock);
    }

    ApplySafeArea(bConsole);
    ApplyFontSizes(bConsole);
    ApplyFriendText(bConsole);
}

// The 360's ui/hud.menu and ui/objective_info.menu, read from its common.ff, where they place things
// differently from the PC's: the compass further in, a smaller stance icon nearer the corner, the use hint
// higher, a taller health bar, and larger text on the hints and the objectives. PC values in the comments.
struct MenuPlace
{
    const char* szMenu;
    float aPosition[2];
};

struct ItemPlace
{
    const char* szMenu;
    const char* szItem;
    float aRect[4];
};

struct ItemTextScale
{
    const char* szMenu;
    const char* szItem;
    float fScale;
};

static constexpr MenuPlace aMenuPlaces[] =
{
    { "Compass",       { -40.0f, -120.0f } },  // -20 -140
    { "stance",        { 75.0f, -50.0f } },    // 90 -70
    { "Cursorhints",   { 0.0f, 60.0f } },      // 0 70
    { "objectiveinfo", { 0.0f, 0.0f } },       // -2 -2
};

static constexpr ItemPlace aItemPlaces[] =
{
    { "stance",        "chRect",            { 0.0f, 0.0f, 50.0f, 50.0f } },    // 0 0 60 60
    { "Health",        "healthbarback",     { 13.0f, 0.0f, 130.0f, 18.0f } },  // 13 0 130 12
    { "Health",        "healthbar",         { 14.0f, 1.0f, 128.0f, 16.0f } },  // 14 1 128 10
    { "Health",        "healthbarcross",    { 0.0f, 3.0f, 12.0f, 12.0f } },    // 0 0 12 12
    { "objectiveinfo", "objectivecheckbox", { 15.0f, 75.0f, 16.0f, 16.0f } },  // 15 80 16 16
    { "objectiveinfo", "objectiveheader",   { 15.0f, 50.0f, 350.0f, 40.0f } }, // 15 55 350 40
};

static constexpr ItemTextScale aItemTextScales[] =
{
    { "MantleHint",    "chRect",            0.35f }, // 0.21
    { "Cursorhints",   "chRect",            0.35f }, // 0.21
    { "objectiveinfo", "objectivecheckbox", 0.38f }, // 0.30
    { "objectiveinfo", "objectiveheader",   0.55f }, // 0.40
};

// menuDef_t and itemDef_t both open with window_t.
static constexpr ptrdiff_t nWindowRect = 0x00;
static constexpr ptrdiff_t nWindowRectClient = 0x60;
static constexpr ptrdiff_t nWindowName = 0xC0;
static constexpr ptrdiff_t nMenuItemCount = 0x218;
static constexpr ptrdiff_t nMenuItems = 0x27C;
static constexpr ptrdiff_t nItemTextScale = 0x28C;

// CG_Init loads ui/hud.txt into the cgame UI context, then looks up "Compass" in it.
static constexpr auto szHudLoadPattern =
    "68 ? ? ? ? E8 ? ? ? ? 8B D8 BE ? ? ? ? E8 ? ? ? ? 68 ? ? ? ? 56 E8 ? ? ? ? 33 DB 83 C4 10";
static constexpr ptrdiff_t nContextOperand = 13;
static constexpr ptrdiff_t nFindMenuCall = 28;
static constexpr ptrdiff_t nAfterLoad = 33;

// Menu_UpdatePosition, menu in ESI: every item's rect from the menu's rect and its own rectClient.
static constexpr auto szUpdatePositionPattern = "83 EC 08 85 F6 74 72 8B 06 8B 4E 04 89 04 24 8B 86 D4 00 00 00";

using FindMenu_t = uint8_t*(__cdecl*)(void* pContext, const char* szName);

static void* pHudContext = nullptr;
static FindMenu_t FindMenu = nullptr;
static void* pUpdatePosition = nullptr;

// The places each menu came with from hud.menu on this map, so turning the setting off puts them back.
static std::array<std::array<float, 2>, std::size(aMenuPlaces)> aStockMenuPlaces{};
static std::array<std::array<float, 4>, std::size(aItemPlaces)> aStockItemPlaces{};
static std::array<float, std::size(aItemTextScales)> aStockTextScales{};

static void UpdatePosition(uint8_t* pMenu)
{
    auto* pFunction = pUpdatePosition;
    __asm
    {
        push esi
        mov esi, pMenu
        call pFunction
        pop esi
    }
}

static uint8_t* FindItem(uint8_t* pMenu, const char* szItem)
{
    const auto nCount = *reinterpret_cast<int32_t*>(pMenu + nMenuItemCount);
    auto** ppItems = *reinterpret_cast<uint8_t***>(pMenu + nMenuItems);

    for (int32_t i = 0; i < nCount; i++)
    {
        const auto* szName = *reinterpret_cast<const char**>(ppItems[i] + nWindowName);
        if (szName && _stricmp(szName, szItem) == 0)
            return ppItems[i];
    }

    return nullptr;
}

static uint8_t* FindPlacedItem(const ItemPlace& place)
{
    auto* pMenu = FindMenu(pHudContext, place.szMenu);
    return pMenu ? FindItem(pMenu, place.szItem) : nullptr;
}

static float* FindTextScale(const ItemTextScale& text)
{
    auto* pMenu = FindMenu(pHudContext, text.szMenu);
    auto* pItem = pMenu ? FindItem(pMenu, text.szItem) : nullptr;
    return pItem ? reinterpret_cast<float*>(pItem + nItemTextScale) : nullptr;
}

static void SaveStockPlaces()
{
    for (size_t i = 0; i < std::size(aMenuPlaces); i++)
    {
        if (auto* pMenu = FindMenu(pHudContext, aMenuPlaces[i].szMenu))
            std::memcpy(aStockMenuPlaces[i].data(), pMenu + nWindowRect, sizeof(aStockMenuPlaces[i]));
    }

    for (size_t i = 0; i < std::size(aItemPlaces); i++)
    {
        if (auto* pItem = FindPlacedItem(aItemPlaces[i]))
            std::memcpy(aStockItemPlaces[i].data(), pItem + nWindowRectClient, sizeof(aStockItemPlaces[i]));
    }

    for (size_t i = 0; i < std::size(aItemTextScales); i++)
    {
        if (const auto* pScale = FindTextScale(aItemTextScales[i]))
            aStockTextScales[i] = *pScale;
    }
}

// What the menus of this map are placed for.
static bool bConsolePlaced = false;

// The item rects follow from these when Menu_UpdatePosition runs.
static void PlaceMenus(bool bConsole)
{
    bConsolePlaced = bConsole;

    for (size_t i = 0; i < std::size(aMenuPlaces); i++)
    {
        const auto* pPosition = bConsole ? aMenuPlaces[i].aPosition : aStockMenuPlaces[i].data();
        if (auto* pMenu = FindMenu(pHudContext, aMenuPlaces[i].szMenu))
            std::memcpy(pMenu + nWindowRect, pPosition, sizeof(aMenuPlaces[i].aPosition));
    }

    for (size_t i = 0; i < std::size(aItemPlaces); i++)
    {
        const auto* pRect = bConsole ? aItemPlaces[i].aRect : aStockItemPlaces[i].data();
        if (auto* pItem = FindPlacedItem(aItemPlaces[i]))
            std::memcpy(pItem + nWindowRectClient, pRect, sizeof(aItemPlaces[i].aRect));
    }

    for (size_t i = 0; i < std::size(aItemTextScales); i++)
    {
        if (auto* pScale = FindTextScale(aItemTextScales[i]))
            *pScale = bConsole ? aItemTextScales[i].fScale : aStockTextScales[i];
    }

    for (const auto* szMenu : { "Compass", "stance", "Cursorhints", "Health", "objectiveinfo" })
    {
        if (auto* pMenu = FindMenu(pHudContext, szMenu))
            UpdatePosition(pMenu);
    }
}

static bool IsConsoleHud()
{
    return OverlordFixSettings.GetInt(PREF_CONSOLEHUD) != 0;
}

// The menus come fresh from the PC's hud.menu on every map load.
static void AfterHudLoad(SafetyHookContext&)
{
    SaveStockPlaces();
    bConsolePlaced = false;
    if (IsConsoleHud())
        PlaceMenus(true);
}

// SCR_DrawScreenField: the main thread every frame, and the client state it is about to read.
static constexpr auto szDrawScreenPattern = "55 8B EC 83 E4 F8 A1 ? ? ? ? 85 C0 74 0A A1 ? ? ? ? 83 F8 05 75 18";
static constexpr ptrdiff_t nClientStateOperand = 16;
static constexpr int32_t nStateActive = 4;

static int32_t* pClientState = nullptr;

// A change made in a level moves the menus there; outside one, the next map load places them.
static void DrawScreen_Hook(SafetyHookContext&)
{
    const auto bConsole = IsConsoleHud();
    if (*pClientState == nStateActive && bConsole != bConsolePlaced)
        PlaceMenus(bConsole);
}

static SafetyHookMid HudLoadHook{};
static SafetyHookMid DrawScreenHook{};

static void HookHudLoad()
{
    auto hudLoad = hook::pattern(szHudLoadPattern);
    auto updatePosition = hook::pattern(szUpdatePositionPattern);
    auto drawScreen = hook::pattern(szDrawScreenPattern);
    if (hudLoad.empty() || updatePosition.empty() || drawScreen.empty())
        return LogWarn("ConsoleHud: hud menu load not found, layout stays the PC one");

    auto* pFindCall = hudLoad.get_first<uint8_t>(nFindMenuCall);
    pHudContext = *hudLoad.get_first<void*>(nContextOperand);
    FindMenu = reinterpret_cast<FindMenu_t>(pFindCall + 5 + *reinterpret_cast<int32_t*>(pFindCall + 1));
    pUpdatePosition = updatePosition.get_first();
    HudLoadHook = safetyhook::create_mid(hudLoad.get_first(nAfterLoad), AfterHudLoad);

    pClientState = *drawScreen.get_first<int32_t*>(nClientStateOperand);
    DrawScreenHook = safetyhook::create_mid(drawScreen.get_first(), DrawScreen_Hook);
}

// The HUD elements the level scripts make. Those scripts carry a 360 branch with its own places and sizes,
// and these tables pair each PC value with the 360 one.
struct HudElem
{
    int32_t nType;        // 0x00
    float fX;             // 0x04
    float fY;             // 0x08
    float fZ;             // 0x0C
    float fFontScale;     // 0x10
    uint8_t pad14[0x20];
    int32_t nWidth;       // 0x34
    int32_t nHeight;      // 0x38
    void* pMaterial;      // 0x3C
    int32_t nFromWidth;   // 0x40
    int32_t nFromHeight;  // 0x44
    uint8_t pad48[0x08];
    float fFromX;         // 0x50
    float fFromY;         // 0x54
    uint8_t pad58[0x28];
};

static_assert(offsetof(HudElem, nWidth) == 0x34);
static_assert(offsetof(HudElem, fFromX) == 0x50);
static_assert(sizeof(HudElem) == 0x80);

struct ElemPlace
{
    float aStock[2];
    float aConsole[2];
    float fTextScale;
};

struct ElemSize
{
    int32_t aStock[2];
    int32_t aConsole[2];
};

static constexpr ElemPlace aElemPlaces[] =
{
    { { 58.0f, 95.0f },    { 68.0f, 35.0f },    1.0f },  // bomb stopwatch
    { { 0.0f, -40.0f },    { 0.0f, -40.0f },    1.25f }, // centred hints
    { { 320.0f, 200.0f },  { 320.0f, 200.0f },  1.25f }, // trainyard crouch hint
    { { -180.0f, 100.0f }, { -225.0f, 100.0f }, 1.25f }, // mission timers
    { { -18.0f, 40.0f },   { -18.0f, 40.0f },   1.3f },  // artillery hint
    { { -130.0f, -43.0f }, { -170.0f, -45.0f }, 1.25f }, // stance and objective hint text
    { { -150.0f, -53.0f }, { -195.0f, -55.0f }, 1.0f },  // stance icon
    { { -140.0f, -33.0f }, { -185.0f, -35.0f }, 1.0f },  // objective icon
    { { 129.0f, 200.0f },  { 150.0f, 190.0f },  1.0f },  // where the stance icon flies to
    { { 60.0f, 180.0f },   { 70.0f, 137.0f },   1.0f },  // where the objective icon flies to
};

static constexpr ElemSize aElemSizes[] =
{
    { { 650, 42 }, { 650, 52 } }, // strip behind the centred hints
    { { 650, 50 }, { 650, 60 } }, // strip behind the stance and objective hints
    { { 60, 60 },  { 65, 65 } },  // stance icon
    { { 55, 55 },  { 60, 60 } },  // stance icon after its flight
    { { 20, 20 },  { 25, 25 } },  // objective icon
    { { 15, 15 },  { 20, 20 } },  // objective icon after its flight
};

// The level title lines, the only elements with this text scale.
static constexpr float fTitleScale = 1.75f;
static constexpr float fConsoleTitleRise = 60.0f;

// Returns how much larger the 360's text is there.
static float PlaceElem(float& fX, float& fY)
{
    for (const auto& place : aElemPlaces)
    {
        if (fX == place.aStock[0] && fY == place.aStock[1])
        {
            fX = place.aConsole[0];
            fY = place.aConsole[1];
            return place.fTextScale;
        }
    }

    return 1.0f;
}

static void SizeElem(int32_t& nWidth, int32_t& nHeight)
{
    for (const auto& size : aElemSizes)
    {
        if (nWidth == size.aStock[0] && nHeight == size.aStock[1])
        {
            nWidth = size.aConsole[0];
            nHeight = size.aConsole[1];
            return;
        }
    }
}

// The server frame, right after it copies the script elements to a player. EDI points at that player's state.
static constexpr auto szHudElemCopyPattern = "8B 17 E8 ? ? ? ? 8D B7 04 FF FF FF E8";
static constexpr ptrdiff_t nAfterHudElemCopy = 7;
static constexpr ptrdiff_t nPlayerHudElems = 0x5C0;
static constexpr size_t nMaxHudElems = 256;

// Only the player's copy changes, so the scripts and saved games keep the PC values.
static void HudElemCopy_Hook(SafetyHookContext& ctx)
{
    if (!IsConsoleHud())
        return;

    auto* pElems = reinterpret_cast<HudElem*>(*reinterpret_cast<uint8_t**>(ctx.edi) + nPlayerHudElems);
    for (size_t i = 0; i < nMaxHudElems && pElems[i].nType != 0; i++)
    {
        auto& elem = pElems[i];
        if (elem.fFontScale == fTitleScale)
            elem.fY -= fConsoleTitleRise;

        elem.fFontScale *= PlaceElem(elem.fX, elem.fY);
        PlaceElem(elem.fFromX, elem.fFromY);
        SizeElem(elem.nWidth, elem.nHeight);
        SizeElem(elem.nFromWidth, elem.nFromHeight);
    }
}

static SafetyHookMid HudElemCopyHook{};

static void HookHudElems()
{
    auto pattern = hook::pattern(szHudElemCopyPattern);
    if (pattern.empty())
        return LogWarn("ConsoleHud: hudelem copy not found, script hints and timers stay the PC ones");

    HudElemCopyHook = safetyhook::create_mid(pattern.get_first(nAfterHudElemCopy), HudElemCopy_Hook);
}

class ConsoleHud
{
public:
    ConsoleHud()
    {
        // CG_RegisterDvars registers this float right after the last of the integers above, on every map load.
        WatchDvar("cg_shock_screenBlendTime", [](Dvar*)
        {
            ApplyHud();
        });

        OverlordFix::onInitEvent() += []()
        {
            HookHudLoad();
            FindFontSizes();
            FindFriendText();
            HookHudElems();
        };

        OverlordFix::onIniFileChange() += []()
        {
            ApplyHud();
        };
    }
} ConsoleHud;
