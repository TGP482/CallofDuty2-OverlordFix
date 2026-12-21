module;

#include <common.hxx>
#include <atomic>
#include <cctype>
#include <format>
#include <d3d9.h>
#include <imgui.h>
#include <backends/imgui_impl_dx9.h>

export module settingspanel;

import cheats;
import common;
import device;
import displaymode;
import engine;
import settings;

static constexpr int nToggleKey = VK_F10;

export struct Option
{
    float fValue;
    const char* szLabel;
};

export struct PanelRow
{
    const char* szHeading;
    const char* szLabel;
    const char* szKey;
    Pref pref;
    float fDefault;
    std::vector<Option> options;
    bool bRestart = false;
    // A percentage of the back buffer, saved as the InternalResolutionX and Y pair.
    bool bRenderScale = false;
    const char* szUnit = "";
};

static std::vector<Option> Numbers(std::initializer_list<float> values)
{
    std::vector<Option> options;
    for (const auto fValue : values)
        options.push_back({ fValue, nullptr });
    return options;
}

// Counted in whole steps, so 0.1 steps do not drift.
static std::vector<Option> Range(float fFirst, float fLast, float fStep)
{
    std::vector<Option> options;
    const auto nSteps = static_cast<int>(std::lround((fLast - fFirst) / fStep));
    for (int i = 0; i <= nSteps; i++)
        options.push_back({ fFirst + fStep * i, nullptr });
    return options;
}

static std::vector<Option> FrameRates()
{
    auto options = Numbers({ 30, 60, 75, 90, 100, 120, 144, 165, 240, 360 });
    options.insert(options.begin(), { { 0, "Unlocked" }, { 1, "Refresh Rate" } });
    return options;
}

static std::vector<Option> Fovs()
{
    auto options = Range(1, 160, 1);
    options[80 - 1].szLabel = "80 (Default)";
    return options;
}

static const std::vector<Option> OffOn{ { 0, "Off" }, { 1, "On" } };

// The back buffer, which the render resolution is a percentage of.
static UINT nOutputW = 0;
static UINT nOutputH = 0;

// Same names, ranges and defaults as the ini.
export const std::vector<PanelRow>& SettingsRows()
{
    static const std::vector<PanelRow> rows
    {
        { "Display" },
        { nullptr, "Display Mode", "Display/DisplayMode", PREF_DISPLAYMODE, 2,
            { { 1, "Fullscreen" }, { 2, "Borderless" }, { 3, "Windowed" } }, true },
        { nullptr, "Render Resolution", "Display/InternalResolutionX", PREF_INTERNALRESOLUTIONX, 100,
            Range(20, 200, 5), true, true, "%" },
        { nullptr, "Scaling Filter", "Display/ScalingFilter", PREF_SCALINGFILTER, 1,
            { { 0, "Point" }, { 1, "Bilinear" } } },
        { nullptr, "Max Frame Rate", "Display/MaxFrameRate", PREF_MAXFRAMERATE, 1, FrameRates() },
        { nullptr, "FPS Counter", "Display/FPSCounter", PREF_FPSCOUNTER, 0, OffOn },
        { nullptr, "HUD Scale", "Display/HudScale", PREF_HUDSCALE, 0, { { 0, "PC" }, { 1, "Console" } } },
        { nullptr, "Hit Indicator", "Display/HitIndicator", PREF_HITINDICATOR, 1, OffOn },
        { "Graphics" },
        { nullptr, "SMAA", "Graphics/SMAA", PREF_SMAA, 0, OffOn },
        { nullptr, "Console Gamma", "Graphics/ConsoleGamma", PREF_CONSOLEGAMMA, 0,
            { { 0, "Off" }, { 1, "Call of Duty 2" }, { 2, "Call of Duty Classic" } } },
        { nullptr, "Ambient Occlusion", "Graphics/SSAO", PREF_SSAO, 0, { { 0, "Off" }, { 1, "SSAO" } }, true },
        { nullptr, "Draw Distance", "Graphics/DrawDistance", PREF_DRAWDISTANCE, 1,
            { { 1, "1x (Default)" }, { 2, "2x" }, { 4, "4x" }, { 6, "6x" }, { 8, "8x" } } },
        { nullptr, "Objective Glow", "Graphics/ObjectiveGlow", PREF_OBJECTIVEGLOW, 1, OffOn },
        { "Field of View" },
        { nullptr, "Field of View", "FieldOfView/FieldOfView", PREF_FIELDOFVIEW, 80, Fovs() },
        { nullptr, "Viewmodel Field of View", "FieldOfView/ViewmodelFieldOfView", PREF_VIEWMODELFIELDOFVIEW, 80,
            Fovs() },
        { "General" },
        { nullptr, "Skip Intro", "General/SkipIntro", PREF_SKIPINTRO, 1, OffOn },
        { nullptr, "Pause On Focus Loss", "General/PauseOnFocusLoss", PREF_PAUSEONFOCUSLOSS, 1, OffOn },
        { nullptr, "Achievement Notification", "General/AchievementNotification", PREF_ACHIEVEMENTNOTIFICATION, 1,
            OffOn },
    };

    return rows;
}

export const std::vector<PanelRow>& ControllerRows()
{
    static const std::vector<PanelRow> rows
    {
        { "General" },
        { nullptr, "Stick Layout", "Controller/StickLayout", PREF_STICKLAYOUT, 0,
            { { 0, "Default" }, { 1, "Southpaw" } } },
        { nullptr, "Button Layout", "Controller/ButtonLayout", PREF_BUTTONLAYOUT, 0,
            { { 0, "Default" }, { 1, "Lefty" }, { 2, "Finest Hour" } } },
        { nullptr, "Look Sensitivity", "Controller/LookSensitivity", PREF_LOOKSENSITIVITY, 5, Range(0.1f, 20, 0.1f) },
        { nullptr, "Look Acceleration", "Controller/LookAcceleration", PREF_LOOKACCELERATION, 1, OffOn },
        { nullptr, "Invert X Axis", "Controller/InvertXAxis", PREF_INVERTXAXIS, 0, OffOn },
        { nullptr, "Invert Y Axis", "Controller/InvertYAxis", PREF_INVERTYAXIS, 0, OffOn },
        { nullptr, "Vibration Strength", "Controller/Vibration", PREF_VIBRATION, 100, Range(0, 200, 10),
            false, false, "%" },
        { nullptr, "Aim Assist", "Controller/AimAssist", PREF_AIMASSIST, 1, OffOn },
    };

    return rows;
}

static int32_t ScalePixels(UINT nSize, int32_t nPercent)
{
    return (std::max)(1, static_cast<int32_t>(std::lround(nSize * nPercent / 100.0)));
}

// 0 in the ini is the back buffer itself.
static float ScalePercent()
{
    const auto nX = OverlordFixSettings.GetInt(PREF_INTERNALRESOLUTIONX);
    if (nX <= 0 || nOutputW == 0)
        return 100.0f;

    return static_cast<float>(std::lround(nX * 100.0 / nOutputW));
}

export float RowValue(const PanelRow& row)
{
    return row.bRenderScale ? ScalePercent() : OverlordFixSettings.GetNumber(row.pref);
}

static std::map<std::string, std::string> ScaleValues(int32_t nPercent)
{
    const auto bWindow = nPercent == 100 || nOutputW == 0;
    const auto szX = bWindow ? "0" : std::to_string(ScalePixels(nOutputW, nPercent));
    const auto szY = bWindow ? "0" : std::to_string(ScalePixels(nOutputH, nPercent));
    return { { "Display/InternalResolutionX", szX }, { "Display/InternalResolutionY", szY } };
}

// So a hand edited ini still lands on a step.
export size_t NearestOption(const std::vector<Option>& options, float fValue)
{
    size_t nBest = 0;
    for (size_t i = 1; i < options.size(); i++)
    {
        if (std::abs(options[i].fValue - fValue) < std::abs(options[nBest].fValue - fValue))
            nBest = i;
    }

    return nBest;
}

static size_t CurrentIndex(const PanelRow& row)
{
    return NearestOption(row.options, RowValue(row));
}

static std::string ValueText(const PanelRow& row)
{
    const auto& option = row.options[CurrentIndex(row)];
    if (row.bRenderScale)
    {
        const auto nPercent = static_cast<int32_t>(option.fValue);
        return std::format("{}% ({}X{})", nPercent, ScalePixels(nOutputW, nPercent), ScalePixels(nOutputH, nPercent));
    }

    return option.szLabel ? option.szLabel : std::format("{:g}{}", option.fValue, row.szUnit);
}

// Set by a change the renderer only picks up on vid_restart, until Apply runs it.
static bool bRestartPending = false;

export bool IsRestartPending()
{
    return bRestartPending;
}

export void SaveRow(const PanelRow& row, float fValue)
{
    if (row.bRenderScale)
        SaveIniValues(ScaleValues(static_cast<int32_t>(fValue)));
    else
        SaveIniValues({ { row.szKey, std::format("{:g}", fValue) } });

    bRestartPending |= row.bRestart;
}

// Steps wrap round at either end.
static void StepRow(const PanelRow& row, int nStep)
{
    const auto nCount = static_cast<int>(row.options.size());
    const auto nIndex = ((static_cast<int>(CurrentIndex(row)) + nStep) % nCount + nCount) % nCount;
    SaveRow(row, row.options[nIndex].fValue);
}

static void RestoreDefaults(const std::vector<PanelRow>& rows)
{
    std::map<std::string, std::string> changes;
    for (const auto& row : rows)
    {
        if (!row.szKey)
            continue;

        bRestartPending |= row.bRestart && RowValue(row) != row.fDefault;

        if (row.bRenderScale)
            changes.merge(ScaleValues(static_cast<int32_t>(row.fDefault)));
        else
            changes[row.szKey] = std::format("{:g}", row.fDefault);
    }

    SaveIniValues(changes);
}

static bool bOpen = false;
static bool bToggleWasDown = false;

static IDirect3DDevice9* pBackendDevice = nullptr;
static LARGE_INTEGER LastFrame{};

// Call of Duty 3 recomp menu: cream text and gold lines, dark text on gold for what is selected.
static constexpr ImVec4 PanelBg{ 0.047f, 0.039f, 0.031f, 0.94f };
static constexpr ImVec4 Border{ 0.682f, 0.557f, 0.365f, 0.80f };
static constexpr ImVec4 Text{ 0.667f, 0.616f, 0.529f, 1.0f };
static constexpr ImVec4 LitText{ 0.047f, 0.039f, 0.031f, 1.0f };
static constexpr ImVec4 Highlight{ 0.682f, 0.557f, 0.365f, 1.0f };
static constexpr ImVec4 Heading{ 0.682f, 0.557f, 0.365f, 1.0f };
static constexpr ImVec4 Button{ 0.282f, 0.227f, 0.082f, 1.0f };
static constexpr ImVec4 ButtonHovered{ 0.482f, 0.392f, 0.224f, 1.0f };
static constexpr ImVec4 Dim{ 0.502f, 0.455f, 0.388f, 1.0f };
static constexpr ImVec4 Line{ 0.682f, 0.557f, 0.365f, 0.35f };

static constexpr std::pair<ImGuiCol, ImVec4> PanelColors[]
{
    { ImGuiCol_WindowBg, PanelBg }, { ImGuiCol_Border, Border }, { ImGuiCol_Text, Text },
    { ImGuiCol_Header, Highlight }, { ImGuiCol_HeaderHovered, Highlight }, { ImGuiCol_HeaderActive, Highlight },
    { ImGuiCol_Button, Button }, { ImGuiCol_ButtonHovered, ButtonHovered }, { ImGuiCol_ButtonActive, ButtonHovered },
    { ImGuiCol_ScrollbarGrab, Highlight }, { ImGuiCol_ScrollbarGrabHovered, ButtonHovered },
    { ImGuiCol_ScrollbarGrabActive, Heading }, { ImGuiCol_Separator, Line }, { ImGuiCol_NavHighlight, Text },
    { ImGuiCol_Tab, Button }, { ImGuiCol_TabHovered, ButtonHovered }, { ImGuiCol_TabSelected, Highlight },
    { ImGuiCol_TabSelectedOverline, Heading },
};

// Polled on the render thread; the window's own messages belong to the game.
static constexpr std::pair<int, ImGuiKey> PanelKeys[]
{
    { VK_UP, ImGuiKey_UpArrow }, { VK_DOWN, ImGuiKey_DownArrow },
    { VK_LEFT, ImGuiKey_LeftArrow }, { VK_RIGHT, ImGuiKey_RightArrow },
    { VK_PRIOR, ImGuiKey_PageUp }, { VK_NEXT, ImGuiKey_PageDown },
    { VK_HOME, ImGuiKey_Home }, { VK_END, ImGuiKey_End },
    { VK_RETURN, ImGuiKey_Enter }, { VK_SPACE, ImGuiKey_Space },
    { VK_ESCAPE, ImGuiKey_Escape }, { VK_BACK, ImGuiKey_Backspace },
};

static bool IsKeyHeld(int nKey)
{
    return (GetAsyncKeyState(nKey) & 0x8000) != 0;
}

static bool IsGameForeground()
{
    const auto hWnd = GameWindow();
    return hWnd != nullptr && GetForegroundWindow() == hWnd;
}

static WNDPROC GameWndProc = nullptr;
static HWND hSubclassed = nullptr;
static std::atomic<int32_t> nWheelDelta = 0;

static bool IsInputMessage(UINT nMessage)
{
    const auto bKey = nMessage >= WM_KEYFIRST && nMessage <= WM_KEYLAST;
    const auto bMouse = nMessage >= WM_MOUSEFIRST && nMessage <= WM_MOUSELAST;
    return bKey || bMouse || nMessage == WM_INPUT;
}

// AddCommand is not thread safe, so the restart goes through the window procedure on the main thread.
static constexpr UINT nRestartMessage = WM_APP + 0x0D2;

static void ApplyRestart()
{
    if (CanAddCommand())
        PostMessageA(GameWindow(), nRestartMessage, 0, 0);

    bRestartPending = false;
}

// F10 on its own would open the window menu and stall the game.
static LRESULT CALLBACK PanelWndProc(HWND hWnd, UINT nMessage, WPARAM wParam, LPARAM lParam)
{
    if (nMessage == nRestartMessage)
    {
        AddCommand("vid_restart\n");
        return 0;
    }

    if (nMessage == WM_MOUSEWHEEL && GameInputBlocked())
        nWheelDelta += GET_WHEEL_DELTA_WPARAM(wParam);

    const auto bSystemF10 = (nMessage == WM_SYSKEYDOWN || nMessage == WM_SYSKEYUP) && wParam == VK_F10;
    if (bSystemF10 || (GameInputBlocked() && IsInputMessage(nMessage)))
        return 0;

    return CallWindowProcA(GameWndProc, hWnd, nMessage, wParam, lParam);
}

// The renderer makes a new window on vid_restart.
static void EnsureSubclassed()
{
    const auto hWnd = GameWindow();
    if (hWnd == nullptr || hWnd == hSubclassed)
        return;

    hSubclassed = hWnd;
    const auto nNewProc = reinterpret_cast<LONG_PTR>(PanelWndProc);
    GameWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(hWnd, GWLP_WNDPROC, nNewProc));
}

static void EnsureContext()
{
    if (ImGui::GetCurrentContext() != nullptr)
        return;

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Held arrows step ten times a second, ImGui's twenty is too fast for settings.
    io.KeyRepeatRate = 0.1f;
}

static bool EnsureBackend(IDirect3DDevice9* pDevice)
{
    if (pBackendDevice == pDevice)
        return true;

    if (pBackendDevice)
        ImGui_ImplDX9_Shutdown();

    pBackendDevice = ImGui_ImplDX9_Init(pDevice) ? pDevice : nullptr;
    return pBackendDevice != nullptr;
}

static void UpdateToggle()
{
    const auto bDown = IsGameForeground() && IsKeyHeld(nToggleKey);
    if (bDown && !bToggleWasDown)
        bOpen = !bOpen;

    bToggleWasDown = bDown;
}

// Kept blocked after closing until the key that closed it is up, so it does not reach the game.
static void UpdateInputBlock()
{
    const auto bClosingKeyHeld = IsKeyHeld(VK_ESCAPE) || IsKeyHeld(nToggleKey) || IsKeyHeld(VK_RETURN)
        || IsKeyHeld(VK_SPACE) || IsKeyHeld(VK_BACK) || IsKeyHeld(VK_LBUTTON);

    GameInputBlocked() = bOpen || (GameInputBlocked() && bClosingKeyHeld);
}

static float FrameSeconds()
{
    LARGE_INTEGER now{};
    LARGE_INTEGER frequency{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);

    auto fSeconds = 1.0f / 60.0f;
    if (LastFrame.QuadPart != 0)
        fSeconds = static_cast<float>(now.QuadPart - LastFrame.QuadPart) / static_cast<float>(frequency.QuadPart);

    LastFrame = now;
    return std::clamp(fSeconds, 0.0001f, 0.25f);
}

static void FeedKeyboard(ImGuiIO& io, bool bForeground)
{
    for (const auto& [nVirtualKey, key] : PanelKeys)
        io.AddKeyEvent(key, bForeground && IsKeyHeld(nVirtualKey));
}

// Borderless stretches the back buffer over the window, so the pointer is mapped back onto it.
static void FeedMouse(ImGuiIO& io, bool bForeground)
{
    const auto hWnd = GameWindow();
    POINT cursor{};
    RECT client{};

    if (!GetCursorPos(&cursor) || !ScreenToClient(hWnd, &cursor) || !GetClientRect(hWnd, &client))
        return;

    const auto fScaleX = io.DisplaySize.x / (std::max)(1.0f, static_cast<float>(client.right));
    const auto fScaleY = io.DisplaySize.y / (std::max)(1.0f, static_cast<float>(client.bottom));
    io.AddMousePosEvent(cursor.x * fScaleX, cursor.y * fScaleY);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, bForeground && IsKeyHeld(VK_LBUTTON));
    io.AddMouseWheelEvent(0.0f, static_cast<float>(nWheelDelta.exchange(0)) / WHEEL_DELTA);
}

static void Section(const char* szTitle)
{
    const auto fEm = ImGui::GetFontSize();
    ImGui::Dummy(ImVec2(0, fEm * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Text, Heading);
    ImGui::TextUnformatted(szTitle);
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, fEm * 0.2f));
}

// The value column's width.
static constexpr float fValueEms = 14.0f;

// A row's place and size: the label left, the value block (an arrow each side of the value) right.
struct RowBox
{
    float fRowW;
    float fRowH;
    float fValueW;
    float fBlockW;
    float fRowX;
    float fRowY;
};

static RowBox MeasureRow()
{
    const auto& style = ImGui::GetStyle();
    RowBox box{};
    box.fRowW = ImGui::GetContentRegionAvail().x;
    box.fRowH = ImGui::GetFrameHeight();
    box.fValueW = ImGui::GetFontSize() * fValueEms;
    box.fBlockW = box.fRowH * 2 + box.fValueW + style.ItemSpacing.x * 2;
    box.fRowX = ImGui::GetCursorPosX();
    box.fRowY = ImGui::GetCursorPosY();
    return box;
}

// For the row just submitted, which is gold while focused or under the mouse.
static const ImVec4& RowTextColor()
{
    return ImGui::IsItemFocused() || ImGui::IsItemHovered() ? LitText : Text;
}

static int ArrowsWhenFocused()
{
    if (!ImGui::IsItemFocused())
        return 0;

    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
        ImGui::GetColorU32(ImGuiCol_Header));

    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))
        return -1;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow))
        return 1;
    return 0;
}

// Label left, arrows and value right; the row is the only nav stop. Returns the step asked for.
static int OptionRow(const char* szLabel, const char* szValue)
{
    const auto& style = ImGui::GetStyle();
    const auto box = MeasureRow();
    ImGui::PushID(szLabel);

    ImGui::Selectable("##row", false, ImGuiSelectableFlags_AllowOverlap, ImVec2(box.fRowW, box.fRowH));
    const auto& textColor = RowTextColor();
    auto nStep = ArrowsWhenFocused();

    ImGui::SetCursorPos(ImVec2(box.fRowX + style.ItemInnerSpacing.x, box.fRowY));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(textColor, "%s", szLabel);

    // Held arrows keep stepping.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav | ImGuiItemFlags_ButtonRepeat, true);
    const auto fBlockX = box.fRowX + box.fRowW - box.fBlockW;
    ImGui::SetCursorPos(ImVec2(fBlockX, box.fRowY));
    if (ImGui::ArrowButton("##dec", ImGuiDir_Left))
        nStep = -1;

    const auto fValueX = fBlockX + box.fRowH + style.ItemSpacing.x;
    const auto fPad = (box.fValueW - ImGui::CalcTextSize(szValue).x) * 0.5f;
    ImGui::SetCursorPos(ImVec2(fValueX + (std::max)(fPad, 0.0f), box.fRowY));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(textColor, "%s", szValue);

    ImGui::SetCursorPos(ImVec2(fValueX + box.fValueW + style.ItemSpacing.x, box.fRowY));
    if (ImGui::ArrowButton("##inc", ImGuiDir_Right))
        nStep = 1;
    ImGui::PopItemFlag();

    ImGui::PopID();
    ImGui::SetCursorPos(ImVec2(box.fRowX, box.fRowY));
    ImGui::Dummy(ImVec2(box.fRowW, box.fRowH));
    return nStep;
}

// The panel is all capitals, the game's own menu is not.
static std::string Upper(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c)
    {
        return static_cast<char>(std::toupper(c));
    });
    return text;
}

static void DrawRows(const std::vector<PanelRow>& rows)
{
    for (const auto& row : rows)
    {
        if (row.szHeading)
        {
            Section(Upper(row.szHeading).c_str());
            continue;
        }

        const auto nStep = OptionRow(Upper(row.szLabel).c_str(), Upper(ValueText(row)).c_str());
        if (nStep != 0)
            StepRow(row, nStep);
    }
}

// A row that runs something on Enter or a click.
static bool ActionRow(const char* szLabel)
{
    const auto& style = ImGui::GetStyle();
    const auto box = MeasureRow();
    ImGui::PushID(szLabel);

    const auto bPressed = ImGui::Selectable("##row", false, 0, ImVec2(box.fRowW, box.fRowH));
    const auto& textColor = RowTextColor();
    // Only for the focus highlight.
    ArrowsWhenFocused();

    ImGui::SetCursorPos(ImVec2(box.fRowX + style.ItemInnerSpacing.x, box.fRowY));
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(textColor, "%s", szLabel);

    ImGui::PopID();
    ImGui::SetCursorPos(ImVec2(box.fRowX, box.fRowY));
    ImGui::Dummy(ImVec2(box.fRowW, box.fRowH));
    return bPressed;
}

static void ToggleRow(const char* szLabel, std::atomic<bool>& bValue)
{
    if (OptionRow(szLabel, bValue ? "ON" : "OFF"))
        bValue = !bValue;
}

// Session only, nothing here goes to the ini.
static void DrawDebug()
{
    Section("PLAYER");
    ToggleRow("INVINCIBILITY", Invincibility());
    ToggleRow("INFINITE AMMO", InfiniteAmmo());

    Section("LEVELS");
    for (const auto& level : Levels())
    {
        if (ActionRow(level.c_str()))
        {
            LoadLevel(level);
            bOpen = false;
        }
    }
}

// Either rows from the ini or its own draw.
struct Page
{
    const char* szTitle;
    const std::vector<PanelRow>& (*pRows)();
    void (*pDraw)() = nullptr;
};

// Debug is last and hidden.
static constexpr Page aPages[]
{
    { "SETTINGS", SettingsRows },
    { "CONTROLLER", ControllerRows },
    { "DEBUG", nullptr, DrawDebug },
};

static int32_t nPage = 0;

static void DrawTabs()
{
    if (!ImGui::BeginTabBar("##pages"))
        return;

    const auto nCount = static_cast<int32_t>(std::size(aPages)) - 1;
    const auto fGaps = ImGui::GetStyle().ItemInnerSpacing.x * (nCount - 1);
    const auto fTabW = (ImGui::GetContentRegionAvail().x - fGaps) / nCount;

    for (int32_t i = 0; i < nCount; i++)
    {
        ImGui::SetNextItemWidth(fTabW);
        ImGui::PushStyleColor(ImGuiCol_Text, i == nPage ? LitText : Text);
        if (ImGui::BeginTabItem(aPages[i].szTitle))
        {
            nPage = i;
            ImGui::EndTabItem();
        }
        ImGui::PopStyleColor();
    }

    ImGui::EndTabBar();
}

static void DrawTitle()
{
    static constexpr auto szTitle = "OVERLORD FIX";
    const auto fPad = (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(szTitle).x) * 0.5f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(fPad, 0.0f));
    ImGui::TextUnformatted(szTitle);
}

// A hint line, then Back, Defaults and Apply on the right.
static void DrawFooter(float fEm)
{
    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Text, Dim);
    ImGui::TextUnformatted(bRestartPending ? "Apply restarts the renderer to use the changed settings" : "");
    ImGui::PopStyleColor();

    const auto fButtonW = fEm * 8;
    const auto fPad = ImGui::GetContentRegionAvail().x - fButtonW * 3 - ImGui::GetStyle().ItemSpacing.x * 2;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(fPad, 0.0f));

    if (ImGui::Button("Back", ImVec2(fButtonW, 0)))
        bOpen = false;

    ImGui::SameLine();
    const auto pRows = aPages[nPage].pRows;
    ImGui::BeginDisabled(!pRows);
    if (ImGui::Button("Defaults", ImVec2(fButtonW, 0)))
        RestoreDefaults(pRows());
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!bRestartPending);
    if (ImGui::Button("Apply", ImVec2(fButtonW, 0)))
        ApplyRestart();
    ImGui::EndDisabled();
}

static void DrawPanel()
{
    const auto* pViewport = ImGui::GetMainViewport();
    const auto fEm = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(pViewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(fEm * 50, fEm * 32), ImGuiCond_Always);

    for (const auto& [col, color] : PanelColors)
        ImGui::PushStyleColor(col, color);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(fEm * 1.6f, fEm * 1.2f));

    constexpr ImGuiWindowFlags nFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar;
    if (ImGui::Begin("##overlordfix", nullptr, nFlags))
    {
        DrawTitle();
        DrawTabs();
        const auto fFooter = ImGui::GetFrameHeightWithSpacing() + fEm;
        const auto& page = aPages[nPage];
        // Named after the page, so each keeps its own scroll.
        ImGui::BeginChild(page.szTitle, ImVec2(0, -fFooter), ImGuiChildFlags_NavFlattened);
        if (page.pDraw)
            page.pDraw();
        else
            DrawRows(page.pRows());
        ImGui::EndChild();
        DrawFooter(fEm);
    }
    ImGui::End();

    ImGui::PopStyleVar(5);
    ImGui::PopStyleColor(static_cast<int>(std::size(PanelColors)));
}

// Builds the frame's draw data; false when the panel is closed.
static bool BuildFrame(float fWidth, float fHeight)
{
    UpdateToggle();
    UpdateInputBlock();
    if (!bOpen)
        return false;

    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(fWidth, fHeight);
    io.DeltaTime = FrameSeconds();
    io.MouseDrawCursor = true;
    // Scale the font with the output height.
    io.FontGlobalScale = (std::max)(1.0f, fHeight / 720.0f);

    const auto bForeground = IsGameForeground();
    FeedKeyboard(io, bForeground);
    FeedMouse(io, bForeground);

    ImGui::NewFrame();
    DrawPanel();

    const auto bBack = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false);
    if (bBack)
        bOpen = false;

    ImGui::Render();
    return true;
}

// A state block does not cover render targets, so those are saved by hand.
static void DrawToBackBuffer(IDirect3DDevice9* pDevice, IDirect3DSurface9* pBackBuffer)
{
    IDirect3DSurface9* pOldTarget = nullptr;
    IDirect3DSurface9* pOldDepth = nullptr;
    pDevice->GetRenderTarget(0, &pOldTarget);
    pDevice->GetDepthStencilSurface(&pOldDepth);
    pDevice->SetRenderTarget(0, pBackBuffer);
    pDevice->SetDepthStencilSurface(nullptr);

    const auto bOpenedScene = SUCCEEDED(pDevice->BeginScene());
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    if (bOpenedScene)
        pDevice->EndScene();

    if (pOldTarget)
    {
        pDevice->SetRenderTarget(0, pOldTarget);
        pOldTarget->Release();
    }

    pDevice->SetDepthStencilSurface(pOldDepth);
    if (pOldDepth)
        pOldDepth->Release();
}

static void Render()
{
    auto* pDevice = GameDevice();
    if (!pDevice)
        return;

    EnsureSubclassed();
    EnsureContext();
    if (!EnsureBackend(pDevice))
        return;

    IDirect3DSurface9* pBackBuffer = nullptr;
    if (FAILED(pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pBackBuffer)) || !pBackBuffer)
        return;

    D3DSURFACE_DESC desc{};
    pBackBuffer->GetDesc(&desc);
    nOutputW = desc.Width;
    nOutputH = desc.Height;

    ImGui_ImplDX9_NewFrame();
    if (BuildFrame(static_cast<float>(desc.Width), static_cast<float>(desc.Height)))
        DrawToBackBuffer(pDevice, pBackBuffer);

    pBackBuffer->Release();
}

class SettingsPanel
{
public:
    SettingsPanel()
    {
        OverlordFix::onPresentEvent() += []()
        {
            Render();
        };

        // vid_restart loads the renderer again, wherever it was asked for.
        OverlordFix::onRendererLoadEvent() += []()
        {
            bRestartPending = false;
        };

        // Its vertex and index buffers live in the default pool.
        OverlordFix::onDeviceResetEvent() += []()
        {
            if (pBackendDevice)
                ImGui_ImplDX9_InvalidateDeviceObjects();
        };
    }
} SettingsPanel;
