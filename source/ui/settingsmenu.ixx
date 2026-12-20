module;

#include <common.hxx>
#include <algorithm>
#include <cstdlib>
#include <format>
#include <optional>

export module settingsmenu;

import achievementlist;
import achievements;
import common;
import engine;
import logging;
import settings;
import settingspanel;

// The F10 panel's settings and the achievements in the game's own options menu, as a section under System. MSAA
// and anisotropic filtering go on the stock Graphics page instead, as more choices on the rows it has. The menu
// files are edited on their way to the engine's precompiler, so none ship with the fix. Single player only.

// LoadScriptFile from its start: the name on the stack, the script back in EAX.
static constexpr auto szLoadScriptFilePattern = "83 EC 44 55 8B 6C 24 4C 56 57 55 68";

// LoadScriptMemory from its start: the length in ECX, the name in EAX, the text on the stack.
static constexpr auto szLoadScriptMemoryPattern = "53 56 8B F1 57 8D 9E B1 04 00 00 8B F8 E8";

// FreeScript past the padding ahead of it, which sets it apart from its inlined copies: the script in ESI.
static constexpr auto szFreeScriptPattern = "CC 8B 46 70 85 C0 74 17 8B 48 FC 83 C0 FC 81 F9 78 56 34 12";
static constexpr ptrdiff_t nFreeScript = 1;

static constexpr ptrdiff_t nScriptText = 0x40;

// Item_Multi_Setting, the text a list shows: the item in EAX.
static constexpr auto szMultiSettingPattern = "51 55 8B A8 EC 02 00 00 85 ED 75 08 B8 ? ? ? ? 5D 59 C3";

static constexpr ptrdiff_t nItemDvar = 0x2C0;
static constexpr ptrdiff_t nItemTypeData = 0x2EC;

static constexpr auto szRestartDvar = "ovf_restart";

// The pages share one menu, and the dvar picks the page it shows.
static constexpr auto szPagesMenu = "overlordfix_settings";
static constexpr auto szPageDvar = "ovf_page";

// The engine drops the whole file over a dvarFloatList with more. A longer list gets this many of its
// choices at a time, see SlideList.
static constexpr size_t nMaxChoices = 31;

// multiDef_t
struct MultiDef
{
    const char* aLabels[32];
    const char* aStrings[32];
    float aValues[32];
    int32_t nCount;
};

// The section starts under the lowest link of the right column, which Back2Fronts adds to, and Back moves
// down to make room for it.
static constexpr std::string_view szLinkRect = "rect 400 ";
static constexpr int32_t nSectionGap = 18;
static constexpr int32_t nFirstLinkGap = 14;
static constexpr int32_t nLinkStep = 13;
static constexpr int32_t nBackGap = 8;
static constexpr auto szBackRect = "rect 385 380";

// The achievements page shows its texts from dvars: each state, the count and the focused row's description.
static constexpr auto szStateDvar = "ovf_achievement_";
static constexpr auto szCountDvar = "ovf_achievements";
static constexpr auto szDescriptionDvar = "ovf_achievement_text";
static constexpr auto szFocusDvar = "ovf_achievement_focus";

// In the page dvar while the reset waits for a yes, and once it got one.
static constexpr auto szResetAsked = "reset";
static constexpr auto szResetConfirmed = "reset_yes";

// The dvar a menu list reads and writes. The fix and the list only meet there.
struct MenuList
{
    std::string szDvar;
    Dvar* pDvar = nullptr;
    float fValue = 0.0f;
    float fShown = 0.0f;
};

struct MenuRow
{
    const PanelRow* pRow;
    std::vector<Option> options;
    MenuList list;
    std::vector<std::string> labels{};
};

struct MenuPage
{
    const char* szTitle;
    std::vector<MenuRow> rows;
};

static std::string Number(float fValue)
{
    return std::format("{:g}", fValue);
}

static float ToFloat(const std::string& szText)
{
    return std::strtof(szText.c_str(), nullptr);
}

static std::string Label(const Option& option, const char* szUnit)
{
    return option.szLabel ? option.szLabel : Number(option.fValue) + szUnit;
}

// A value between the steps still gets its place in the list, or the menu would show the nearest one.
static void EnsureOption(MenuRow& row)
{
    const auto fValue = RowValue(*row.pRow);
    const auto AtOrPast = [fValue](const Option& option) { return option.fValue > fValue - 0.001f; };
    const auto it = std::find_if(row.options.begin(), row.options.end(), AtOrPast);
    if (it == row.options.end() || it->fValue > fValue + 0.001f)
        row.options.insert(it, { fValue, nullptr });
}

static MenuRow MakeRow(const PanelRow& row)
{
    const std::string szKey = row.szKey;
    return { &row, row.options, { "ovf_" + szKey.substr(szKey.find('/') + 1) } };
}

// The stock Anti-aliasing list with 8x, on the mod's MSAA setting.
static MenuRow& Antialiasing()
{
    static const PanelRow msaa{ nullptr, "MSAA", "Graphics/MSAA", PREF_MSAA, 0,
        { { 0, "@MENU_OFF" }, { 2, "@MENU_2X" }, { 4, "@MENU_4X" }, { 8, "8x" } }, true };
    static auto row = MakeRow(msaa);
    return row;
}

// The stock Texture Filter list, its Anisotropic split into the levels. From 2 up the value is the level.
static constexpr float fBilinear = 0.0f;
static constexpr float fTrilinear = 1.0f;
static const std::vector<Option> TextureFilters
{
    { fBilinear, "@MENU_BILINEAR" }, { fTrilinear, "@MENU_TRILINEAR" }, { 2, "Anisotropic 2x" },
    { 4, "Anisotropic 4x" }, { 8, "Anisotropic 8x" }, { 16, "Anisotropic 16x" },
};
static MenuList TextureFilterList{ "ovf_TextureFilter" };

// One page for each heading of the panel's settings, and the controller ones ahead of General.
static std::vector<MenuPage> MakePages()
{
    std::vector<MenuPage> pages;
    for (const auto& row : SettingsRows())
    {
        if (row.szHeading)
            pages.push_back({ row.szHeading });
        else
            pages.back().rows.push_back(MakeRow(row));
    }

    MenuPage controller{ "Controller" };
    for (const auto& row : ControllerRows())
    {
        if (!row.szHeading)
            controller.rows.push_back(MakeRow(row));
    }
    pages.insert(pages.end() - 1, std::move(controller));
    return pages;
}

static std::vector<MenuPage>& Pages()
{
    static auto pages = MakePages();
    return pages;
}

static std::string ListKeywords(const MenuList& list, const std::vector<Option>& options, const char* szUnit = "")
{
    auto s = std::format("dvar \"{}\" dvarFloatList {{", list.szDvar);
    for (size_t i = 0; i < (std::min)(options.size(), nMaxChoices); i++)
        s += std::format(" \"{}\" {}", Label(options[i], szUnit), Number(options[i].fValue));
    return s + " }";
}

// A rect has to end its line: the parser takes whatever follows it there for the alignment.
static constexpr auto szRowStyle =
    "origin OPTIONS_ITEM_ORIGIN textstyle OPTIONS_ITEM_TEXT_STYLE textalign OPTIONS_ITEM_ALIGN "
    "textaligny OPTIONS_ITEM_ALIGN_Y textscale OPTIONS_CONTROL_TXTSCALE style WINDOW_STYLE_FILLED "
    "backcolor OPTIONS_CONTROL_BACKCOLOR forecolor OPTIONS_CONTROL_FORECOLOR visible 1";

// Label and value are items of their own, as on the stock pages.
static std::string RowItems(const MenuRow& row, int32_t nY, const std::string& szShownOn)
{
    auto s = std::format("itemDef {{ name ovf_label type ITEM_TYPE_BUTTON text \"{}\" rect 0 {} 1 13\n"
        "textalignx OPTIONS_ITEM_ALIGN_X {} decoration {} }}\n", row.pRow->szLabel, nY, szRowStyle, szShownOn);

    s += std::format("itemDef {{ name ovf_value group ovf_rows type ITEM_TYPE_MULTI text \" \" {} "
        "rect 0 {} OPTIONS_BIND_SIZE\ntextalignx OPTIONS_BIND_ALIGN_X {} mouseEnter {{ play \"mouse_over\"; }} "
        "action {{ play \"mouse_click\"; }} {} }}\n",
        ListKeywords(row.list, row.options, row.pRow->szUnit), nY, szRowStyle, szShownOn);
    return s;
}

static std::string ButtonItem(const char* szName, const char* szText, int32_t nX, int32_t nY,
    const std::string& szShownOn, const std::string& szAction)
{
    return std::format(R"(itemDef {{ name {} group ovf_rows text "{}" type ITEM_TYPE_BUTTON
textscale .35 style UI_BUTTON_STYLE textstyle UI_BUTTON_TEXT_STYLE rect {} {} 100 20
origin OPTIONS_ITEM_ORIGIN textalign 1 textalignx 50 textaligny 14
forecolor UI_BUTTON_TEXT_COLOR backcolor UI_BUTTON_BACK_COLOR visible 1
{} mouseEnter {{ play "mouse_over"; }}
action {{ play "mouse_click"; {} }} }}
)", szName, szText, nX, nY, szShownOn, szAction);
}

// Shown while a changed setting waits for vid_restart. As on the stock graphics page, not while the player is dead.
static std::string ApplyItem()
{
    return ButtonItem("ovf_apply", "@MENU_APPLY", 90, 220, std::format("dvarTest \"{}\" showDvar {{ \"1\" }}",
        szRestartDvar), "execOnDvarIntValue g_reloading 0 \"vid_restart\";");
}

static std::string TitleItem(const char* szTitle, const std::string& szShownOn)
{
    return std::format(R"(itemDef {{ type ITEM_TYPE_TEXT origin HEADER_ORIGIN forecolor 1 1 1 1 text "{}"
textfont UI_FONT_NORMAL textscale HEADER_SIZE visible 1 decoration {} }}
)", szTitle, szShownOn);
}

static std::string PageItems(const MenuPage& page, size_t nPage)
{
    const auto szShownOn = std::format("dvarTest \"{}\" showDvar {{ \"{}\" }}", szPageDvar, nPage);
    auto s = TitleItem(page.szTitle, szShownOn);

    int32_t nY = 0;
    for (const auto& row : page.rows)
    {
        s += RowItems(row, nY, szShownOn);
        nY += 15;
    }
    return s;
}

// The page after the settings ones.
static std::string AchievementsPage()
{
    return std::to_string(Pages().size());
}

// Text a dvar holds, in the value column.
static std::string DvarItem(const std::string& szDvar, int32_t nY, const std::string& szShownOn)
{
    return std::format("itemDef {{ type ITEM_TYPE_TEXT dvar \"{}\" rect 0 {} OPTIONS_BIND_SIZE\n"
        "textalignx OPTIONS_BIND_ALIGN_X {} decoration {} }}\n", szDvar, nY, szRowStyle, szShownOn);
}

// The mouse and the pad run mouseEnter, the arrow keys onFocus.
static std::string AchievementItems()
{
    const auto szPage = AchievementsPage();
    const auto ShownOn = [](const std::string& szPages)
    {
        return std::format("dvarTest \"{}\" showDvar {{ {} }}", szPageDvar, szPages);
    };
    const auto szShownOn = ShownOn(std::format("\"{}\" ; \"{}\" ; \"{}\"", szPage, szResetAsked, szResetConfirmed));
    const auto szShownAsking = ShownOn(std::format("\"{}\"", szResetAsked));
    const auto szShownElse = ShownOn(std::format("\"{}\" ; \"{}\"", szPage, szResetConfirmed));

    const auto& text = AchievementPageText();
    auto s = TitleItem(text.szTitle, szShownOn) + DvarItem(szCountDvar, -15, szShownOn);

    int32_t nY = 0;
    const auto achievements = Achievements();
    for (size_t i = 0; i < achievements.size(); i++)
    {
        const auto szFocus = std::format("setdvar {} \"{}\";", szFocusDvar, i);
        s += std::format("itemDef {{ name ovf_achievement group ovf_rows type ITEM_TYPE_BUTTON text \"{}\" "
            "rect 0 {} OPTIONS_BIND_SIZE\ntextalignx OPTIONS_ITEM_ALIGN_X {} "
            "mouseEnter {{ play \"mouse_over\"; {} }} onFocus {{ {} }} {} }}\n",
            TextOf(achievements[i]).szName, nY, szRowStyle, szFocus, szFocus, szShownOn);
        s += DvarItem(szStateDvar + std::to_string(i), nY, szShownOn);
        nY += 15;
    }

    s += std::format("itemDef {{ type ITEM_TYPE_TEXT dvar \"{}\" autowrapped rect 0 200 320 26\n"
        "textalignx OPTIONS_ITEM_ALIGN_X {} decoration {} }}\n", szDescriptionDvar, szRowStyle, szShownOn);

    const auto GoTo = [](const std::string& szTo, const char* szItem)
    {
        return std::format("setdvar {} \"{}\"; setfocus {};", szPageDvar, szTo, szItem);
    };
    s += ButtonItem("ovf_reset", text.szReset, 90, 245, szShownElse, GoTo(szResetAsked, "ovf_reset_no"));
    s += std::format("itemDef {{ type ITEM_TYPE_TEXT text \"{}\" rect 0 240 1 13\n"
        "textalignx OPTIONS_ITEM_ALIGN_X {} decoration {} }}\n", text.szAskReset, szRowStyle, szShownAsking);
    s += ButtonItem("ovf_reset_yes", "@MENU_YES", 30, 260, szShownAsking, GoTo(szResetConfirmed, "ovf_reset"));
    s += ButtonItem("ovf_reset_no", "@MENU_NO", 150, 260, szShownAsking, GoTo(szPage, "ovf_reset"));
    return s;
}

// hide drops the focus too, or the keys would still change a row of the page shown before.
static std::string PagesMenu()
{
    auto s = std::format(R"(menuDef {{ name {} fullScreen 0 rect OPTIONS_WINDOW_POS OPTIONS_WINDOW_SIZE
focusColor GLOBAL_FOCUSED_COLOR soundloop ""
onOpen {{ setdvar ui_background_gradient_show "1"; hide ovf_rows; show ovf_rows; }}
onESC {{ close options_menu; }}
)", szPagesMenu);

    const auto& pages = Pages();
    for (size_t i = 0; i < pages.size(); i++)
        s += PageItems(pages[i], i);
    return s + AchievementItems() + ApplyItem() + "}\n";
}

static constexpr auto szLinkStyle =
    "type ITEM_TYPE_BUTTON style WINDOW_STYLE_EMPTY textstyle TEXT_ON_BG_STYLE textalign 0 textalignx 0 "
    "textaligny 12 forecolor .9 .9 .9 1 visible 1 textfont UI_FONT_NORMAL";

// Where the section goes, and the pages each link closes first.
struct Section
{
    int32_t nY;
    std::string szCloses;
};

static int32_t LinkY(const Section& section, size_t nLink)
{
    return section.nY + nFirstLinkGap + nLinkStep * static_cast<int32_t>(nLink);
}

static std::string LinkItem(const Section& section, const char* szTitle, size_t nPage)
{
    return std::format("itemDef {{ name ovf_link text \"{}\" rect 400 {} 130 13\ntextscale .3 {} "
        "mouseEnter {{ play \"mouse_over\"; }} action {{ play \"mouse_click\"; {} close {}; setdvar {} \"{}\"; "
        "open {}; }} }}\n",
        szTitle, LinkY(section, nPage), szLinkStyle, section.szCloses, szPagesMenu, szPageDvar, nPage, szPagesMenu);
}

static std::string SectionItems(const Section& section)
{
    auto s = std::format("itemDef {{ name ovf_section text \"Overlord Fix Settings\" rect 385 {} 130 13\n"
        "textscale .35 {} decoration }}\n", section.nY, szLinkStyle);

    const auto& pages = Pages();
    for (size_t i = 0; i < pages.size(); i++)
        s += LinkItem(section, pages[i].szTitle, i);
    return s + LinkItem(section, AchievementPageText().szTitle, pages.size());
}

static int32_t LastLinkY(const std::string& s)
{
    int32_t nLast = 0;
    for (auto n = s.find(szLinkRect); n != std::string::npos; n = s.find(szLinkRect, n + 1))
        nLast = (std::max)(nLast, std::atoi(s.c_str() + n + szLinkRect.size()));
    return nLast;
}

// The pages the menu closes along with itself, which a mod's own pages join.
static std::string PageCloses(const std::string& s)
{
    const auto nStart = s.find("onClose");
    const auto nEnd = nStart == std::string::npos ? nStart : s.find('}', nStart);
    std::string szCloses;
    for (auto n = s.find("close ", nStart); n < nEnd; n = s.find("close ", n + 1))
        szCloses += s.substr(n, s.find(';', n) + 1 - n) + " ";
    return szCloses;
}

// Every stock link and the menu itself close the credits page, so ours closes alongside it.
static void CloseWithStock(std::string& s)
{
    static constexpr std::string_view szAnchor = "close options_credits;";
    const auto szCloses = std::format(" close {};", szPagesMenu);
    for (auto n = s.find(szAnchor); n != std::string::npos; n = s.find(szAnchor, n + szAnchor.size()))
        s.insert(n + szAnchor.size(), szCloses);
}

static bool PatchOptions(std::string& s)
{
    const Section section{ LastLinkY(s) + nSectionGap, PageCloses(s) };
    CloseWithStock(s);

    const auto nBackText = s.find("\"@MENU_BACK\"");
    const auto nBackItem = nBackText == std::string::npos ? nBackText : s.rfind("itemDef", nBackText);
    const auto nBackRect = nBackItem == std::string::npos ? nBackItem : s.find(szBackRect, nBackItem);
    if (nBackRect == std::string::npos || section.szCloses.empty())
        return false;

    for (auto& page : Pages())
    {
        for (auto& row : page.rows)
        {
            row.options = row.pRow->options;
            EnsureOption(row);

            row.labels.clear();
            for (const auto& option : row.options)
                row.labels.push_back(Label(option, row.pRow->szUnit));
        }
    }

    const auto nBackY = LinkY(section, Pages().size() + 1) + nBackGap;

    // Back to front, so the earlier positions hold.
    s.insert(s.rfind('}'), PagesMenu());
    s.replace(nBackRect, std::strlen(szBackRect), std::format("rect 385 {}", nBackY));
    s.insert(nBackItem, SectionItems(section));
    return true;
}

// Puts our dvar and choices where the stock ones are, from the dvar keyword to the end of its list.
static bool ReplaceList(std::string& s, std::string_view szStockDvar, const std::string& szKeywords)
{
    const auto nStart = s.find(szStockDvar);
    const auto nEnd = nStart == std::string::npos ? nStart : s.find('}', nStart);
    if (nEnd == std::string::npos)
        return false;

    s.replace(nStart, nEnd + 1 - nStart, szKeywords);
    return true;
}

// Stock labels without the decoration the others have, so the arrows stop on them.
static constexpr std::string_view aFocusableLabels[] =
{
    "\"@MENU_NUMBER_OF_DYNAMIC_LIGHTS\"", "\"@MENU_ZFEATHER_SMOKE\"", "\"@MENU_NUMBER_OF_CORPSES\""
};

static bool PatchGraphics(std::string& s)
{
    for (const auto szLabel : aFocusableLabels)
    {
        const auto n = s.find(szLabel);
        if (n != std::string::npos)
            s.insert(n + szLabel.size(), " decoration");
    }

    return ReplaceList(s, "dvar \"ui_r_aasamples\"", ListKeywords(Antialiasing().list, Antialiasing().options)) &&
        ReplaceList(s, "dvar \"ui_r_texturemode\"", ListKeywords(TextureFilterList, TextureFilters));
}

// A patch returns false when a mod's own file has no place for it, and the file stays as it was.
struct MenuFile
{
    const char* szName;
    bool (*Patch)(std::string& s);
};

static constexpr MenuFile aMenuFiles[]
{
    { "ui/options.menu", PatchOptions },
    { "ui/options_graphics.menu", PatchGraphics },
};

static void* pLoadScriptMemory = nullptr;
static void* pFreeScript = nullptr;

static uint8_t* ScriptFromText(const std::string& text, const char* szName)
{
    auto* pFunction = pLoadScriptMemory;
    const auto* pText = text.c_str();
    const auto nLength = text.size();
    uint8_t* pScript = nullptr;
    __asm
    {
        mov ecx, nLength
        mov eax, szName
        push pText
        call pFunction
        add esp, 4
        mov pScript, eax
    }
    return pScript;
}

static void FreeScript(uint8_t* pScript)
{
    auto* pFunction = pFreeScript;
    __asm
    {
        push esi
        mov esi, pScript
        call pFunction
        pop esi
    }
}

static SafetyHookInline LoadScriptFileHook{};

static uint8_t* __cdecl LoadScriptFile_Hook(const char* szName)
{
    auto* pScript = LoadScriptFileHook.ccall<uint8_t*>(szName);
    const auto IsNamed = [szName](const MenuFile& file) { return _stricmp(szName, file.szName) == 0; };
    const auto* pFile = std::find_if(std::begin(aMenuFiles), std::end(aMenuFiles), IsNamed);
    if (!pScript || pFile == std::end(aMenuFiles))
        return pScript;

    // Comments are already out of it.
    std::string text = *reinterpret_cast<const char**>(pScript + nScriptText);
    if (!pFile->Patch(text))
    {
        LogWarn("SettingsMenu: {} is not laid out as the stock one, left as it is", szName);
        return pScript;
    }

    FreeScript(pScript);
    return ScriptFromText(text, szName);
}

// A menu list only writes its dvar, so a value that moved was picked by the player.
static std::optional<float> PickedValue(const MenuList& list)
{
    if (!list.pDvar)
        return std::nullopt;

    const auto fDvar = std::strtof(list.pDvar->szValue, nullptr);
    return fDvar != list.fShown ? std::optional(fDvar) : std::nullopt;
}

// After a pick it always writes, as the setting may have refused the value.
static void ShowValue(MenuList& list, float fValue, bool bPicked)
{
    if (list.pDvar && !bPicked && fValue == list.fValue)
        return;

    const auto szShown = Number(fValue);
    list.fValue = fValue;
    list.fShown = ToFloat(szShown);
    list.pDvar = SetDvarText(list.szDvar.c_str(), szShown.c_str());
}

// Any value not picked here follows the setting, which the panel and the ini change too.
static void SyncRow(MenuRow& row)
{
    const auto fPicked = PickedValue(row.list);
    if (fPicked)
        SaveRow(*row.pRow, *fPicked);

    const auto nOption = NearestOption(row.options, RowValue(*row.pRow));
    ShowValue(row.list, row.options[nOption].fValue, fPicked.has_value());
}

// r_textureMode in the renderer's order. The anisotropic level only counts in the last one.
static constexpr int32_t nModeTrilinear = 3;
static constexpr int32_t nModeAnisotropic = 4;
static const Dvar* pTextureMode = nullptr;

static float TextureFilter()
{
    const auto nLevel = OverlordFixSettings.GetInt(PREF_ANISOTROPICFILTERING);
    if (pTextureMode->nValue == nModeAnisotropic && nLevel >= 2)
        return static_cast<float>(nLevel);
    return pTextureMode->nValue >= nModeTrilinear ? fTrilinear : fBilinear;
}

static void SetTextureFilter(float fFilter)
{
    const auto* szMode = "anisotropic";
    if (fFilter == fBilinear)
        szMode = "bilinear";
    else if (fFilter == fTrilinear)
        szMode = "trilinear";
    else
        SaveIniValues({ { "Graphics/AnisotropicFiltering", Number(fFilter) } });

    SetDvarText("r_textureMode", szMode);
    // The page's Apply copies this one back over it.
    SetDvarText("ui_r_texturemode", szMode);
}

static void SyncTextureFilter()
{
    if (!pTextureMode)
        return;

    const auto fPicked = PickedValue(TextureFilterList);
    if (fPicked)
        SetTextureFilter(*fPicked);

    const auto nOption = NearestOption(TextureFilters, TextureFilter());
    ShowValue(TextureFilterList, TextureFilters[nOption].fValue, fPicked.has_value());
}

static const MenuRow* FindLongRow(std::string_view dvar)
{
    for (const auto& page : Pages())
    {
        for (const auto& row : page.rows)
        {
            if (row.options.size() > nMaxChoices && row.list.szDvar == dvar)
                return &row;
        }
    }
    return nullptr;
}

// Keeps the current value in the middle of what the list holds, with the ends joined, so it steps and
// wraps as if it held every choice.
static void SlideList(MultiDef& multi, const MenuRow& row)
{
    constexpr auto nMiddle = nMaxChoices / 2;
    const auto nCurrent = NearestOption(row.options, row.list.fShown);
    const auto nSize = row.options.size();
    const auto ValueAt = [&row](size_t n) { return ToFloat(Number(row.options[n].fValue)); };
    if (multi.aValues[nMiddle] == ValueAt(nCurrent))
        return;

    for (size_t i = 0; i < nMaxChoices; i++)
    {
        const auto n = (nCurrent + nSize - nMiddle + i) % nSize;
        multi.aLabels[i] = row.labels[n].c_str();
        multi.aValues[i] = ValueAt(n);
    }
}

// Runs for every list drawn, so it is in place before a key can step it.
static void MultiSetting_Hook(SafetyHookContext& ctx)
{
    const auto* szDvar = *reinterpret_cast<const char**>(ctx.eax + nItemDvar);
    auto* pMulti = *reinterpret_cast<MultiDef**>(ctx.eax + nItemTypeData);
    if (!szDvar || !pMulti)
        return;

    if (const auto* pRow = FindLongRow(szDvar))
        SlideList(*pMulti, *pRow);
}

static SafetyHookMid MultiSettingHook{};

static void ShowText(const std::string& szDvar, const std::string& szText)
{
    if (StringDvarText(szDvar.c_str()) != szText)
        SetDvarText(szDvar.c_str(), szText.c_str());
}

static void SyncAchievements()
{
    const auto szPage = StringDvarText(szPageDvar);
    if (szPage == szResetConfirmed)
    {
        ResetAchievements();
        ShowText(szPageDvar, AchievementsPage());
    }
    else if (szPage != szResetAsked && szPage != AchievementsPage())
        return;

    const auto& text = AchievementPageText();
    const auto achievements = Achievements();
    const auto szFocus = StringDvarText(szFocusDvar);
    for (size_t i = 0; i < achievements.size(); i++)
    {
        const auto& achievement = achievements[i];
        ShowText(szStateDvar + std::to_string(i), achievement.bUnlocked ? text.szUnlocked : text.szLocked);
        if (szFocus != std::to_string(i))
            continue;

        const auto& own = TextOf(achievement);
        const auto bLockedText = !achievement.bUnlocked && own.szLockedDescription;
        ShowText(szDescriptionDvar, bLockedText ? own.szLockedDescription : own.szDescription);
    }

    const auto nUnlocked = std::ranges::count_if(achievements, &Achievement::bUnlocked);
    const auto nPercent = nUnlocked * 100 / achievements.size();
    ShowText(szCountDvar, std::format("{} / {} ({}%)", nUnlocked, achievements.size(), nPercent));
}

static void Update()
{
    for (auto& page : Pages())
    {
        for (auto& row : page.rows)
            SyncRow(row);
    }

    SyncRow(Antialiasing());
    SyncTextureFilter();
    SyncAchievements();

    static bool bShown = true;
    if (bShown != IsRestartPending())
    {
        bShown = !bShown;
        SetDvarText(szRestartDvar, bShown ? "1" : "0");
    }
}

class SettingsMenu
{
public:
    SettingsMenu()
    {
        WatchDvar("r_textureMode", [](Dvar* pDvar)
        {
            pTextureMode = pDvar;
        });

        OverlordFix::onInitEvent() += []()
        {
            auto loadScriptFile = hook::pattern(szLoadScriptFilePattern);
            auto loadScriptMemory = hook::pattern(szLoadScriptMemoryPattern);
            auto freeScript = hook::pattern(szFreeScriptPattern);
            auto multiSetting = hook::pattern(szMultiSettingPattern);
            if (loadScriptFile.empty() || loadScriptMemory.empty() || freeScript.empty() || multiSetting.empty())
                return LogWarn("SettingsMenu: menu loader not found, options menu left stock");

            pLoadScriptMemory = loadScriptMemory.get_first();
            pFreeScript = freeScript.get_first(nFreeScript);
            MultiSettingHook = safetyhook::create_mid(multiSetting.get_first(), MultiSetting_Hook);
            LoadScriptFileHook = safetyhook::create_inline(loadScriptFile.get_first(), LoadScriptFile_Hook);
            OverlordFix::onOverlayEvent() += Update;
        };
    }
} SettingsMenu;
