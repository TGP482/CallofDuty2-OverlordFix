module;

#include <common.hxx>

export module ultrawide;

import common;
import displaymode;
import engine;
import logging;

// For r_aspectRatio auto R_SetVidConfig picks 4:3, 16:10 or 16:9, so a wider display gets a stretched
// 16:9 frame. Given the real shape, CG_CalcFov widens the view around the same vertical fov and the HUD's
// edge placements reach the screen edges. Full screen placements would then stretch over the whole width,
// so while a menu, a loading screen or a video is up they are held to a centred 16:9 area. Thin full width
// strips such as the menu borders still reach the edges, and black bars cover the game beside a menu.

static constexpr int32_t nAspectAuto = 0;
static constexpr float fWidescreen = 16.0f / 9.0f;
static constexpr float fVirtualWidth = 640.0f;

// ScrPlace_ApplyX and ScrPlace_ApplyRect, each at its HORIZONTAL_ALIGN_FULLSCREEN case, which multiplies x
// (and the width) by scaleVirtualToFull.x. ApplyX has x in EAX; ApplyRect x in ECX, width EAX, height EDX.
static constexpr auto szApplyXPattern = "D9 05 ? ? ? ? D8 08 D9 18 C3 D9 05 ? ? ? ? D8 08 D8 05";
static constexpr auto szApplyRectPattern = "D9 05 ? ? ? ? D8 09 D9 19 D9 05 ? ? ? ? EB";
static constexpr ptrdiff_t nFullScaleOperand = 2;

// ScreenPlacement from ScrPlace_SetupViewport: scaleVirtualToFull.x, then realViewportSize.
static constexpr ptrdiff_t nPlacementFullScaleX = 0x08;
static constexpr ptrdiff_t nPlacementViewportW = 0x2C;
static constexpr ptrdiff_t nPlacementViewportH = 0x30;

// SCR_DrawScreenField reads the client state, then the key catchers.
static constexpr auto szClientStatePattern = "A1 ? ? ? ? 83 F8 05 75 18 6A 00 6A 00 68";
static constexpr auto szKeyCatchersPattern = "F6 05 ? ? ? ? 08 74 0E 83 3D ? ? ? ? 01 74 05 E8";

static constexpr ptrdiff_t nUiRefreshCall = 18;

// UI_FillRect: the white material, then R_AddCmdDrawStretchPic(x, y, w, h, s0, t0, s1, t1, color, material).
static constexpr auto szFillRectPattern = "A1 ? ? ? ? 8B 4C 24 1C 8B 54 24 18 50 8B 44 24 18 51 8B 4C 24 18 "
    "6A 00 6A 00 6A 00 6A 00 52 8B 54 24 28 50 51 52 FF 15";
static constexpr ptrdiff_t nWhiteOperand = 1;
static constexpr ptrdiff_t nStretchPicOperand = 41;

static constexpr int32_t nStateActive = 4;
static constexpr int32_t nCatcherUi = 8;

// Below half the screen's height a full width rect is a border or a band, not a picture.
static constexpr float fStripHeight = 240.0f;

using StretchPic_t = void(__cdecl*)(float fX, float fY, float fW, float fH, float fS0, float fT0, float fS1,
    float fT1, const float* pColor, void* pMaterial);

static const uint8_t* pPlacement = nullptr;
static const int32_t* pClientState = nullptr;
static const int32_t* pKeyCatchers = nullptr;
static void** ppWhite = nullptr;
static StretchPic_t* ppStretchPic = nullptr;

static SafetyHookMid ApplyXHook{};
static SafetyHookMid ApplyRectHook{};
static SafetyHookMid UiRefreshHook{};

// The window's client area is what is on screen in every display mode, whatever the frame's own size.
static float DisplayAspect(const VidConfig& config)
{
    RECT client{};
    const auto hWnd = GameWindow();
    if (hWnd && GetClientRect(hWnd, &client) && client.right > 0 && client.bottom > 0)
        return static_cast<float>(client.right) / static_cast<float>(client.bottom);

    return static_cast<float>(config.nWidth) / static_cast<float>(config.nHeight);
}

static void ApplyAspect()
{
    auto* pConfig = RendererVidConfig();
    const auto* pAspectRatio = FindDvar("r_aspectRatio");
    if (!pConfig || !pAspectRatio || pAspectRatio->nValue != nAspectAuto)
        return;

    const auto fAspect = DisplayAspect(*pConfig);
    if (fAspect <= fWidescreen + 0.01f)
        return;

    pConfig->fAspect = fAspect;
    pConfig->fPixelAspect = static_cast<float>(pConfig->nHeight) * fAspect / static_cast<float>(pConfig->nWidth);
    LogInfo("Ultrawide: aspect {:.3f}", fAspect);
}

static float PlacementValue(ptrdiff_t nOffset)
{
    return *reinterpret_cast<const float*>(pPlacement + nOffset);
}

static bool InMenuOrLoading()
{
    return *pClientState != nStateActive || (*pKeyCatchers & nCatcherUi) != 0;
}

static bool IsStrip(const float* pX, const float* pWidth, const float* pHeight)
{
    return pWidth && *pX <= 0.0f && *pX + *pWidth >= fVirtualWidth && *pHeight < fStripHeight;
}

// Runs ahead of the multiply, so x and the width are pre-divided by the scale the case applies.
static void HoldToWidescreen(float* pX, float* pWidth, const float* pHeight)
{
    if (!InMenuOrLoading() || IsStrip(pX, pWidth, pHeight))
        return;

    const auto fFullScale = PlacementValue(nPlacementFullScaleX);
    const auto fViewportW = PlacementValue(nPlacementViewportW);
    const auto fAreaW = PlacementValue(nPlacementViewportH) * fWidescreen;
    if (fFullScale <= 0.0f || fAreaW >= fViewportW)
        return;

    const auto fAreaScale = fAreaW / fVirtualWidth;
    const auto fOffset = (fViewportW - fAreaW) * 0.5f;
    *pX = (*pX * fAreaScale + fOffset) / fFullScale;

    if (pWidth)
        *pWidth *= fAreaScale / fFullScale;
}

// Just before UI_Refresh draws a menu over the game.
static void DrawSideBars(SafetyHookContext&)
{
    static constexpr float aBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    const auto fViewportW = PlacementValue(nPlacementViewportW);
    const auto fViewportH = PlacementValue(nPlacementViewportH);
    const auto fBarW = (fViewportW - fViewportH * fWidescreen) * 0.5f;
    if (fBarW < 1.0f || !*ppStretchPic || !*ppWhite)
        return;

    (*ppStretchPic)(0.0f, 0.0f, fBarW, fViewportH, 0.0f, 0.0f, 0.0f, 0.0f, aBlack, *ppWhite);
    (*ppStretchPic)(fViewportW - fBarW, 0.0f, fBarW, fViewportH, 0.0f, 0.0f, 0.0f, 0.0f, aBlack, *ppWhite);
}

template<class T>
static T Operand(const char* szPattern, ptrdiff_t nOffset)
{
    auto pattern = hook::pattern(szPattern);
    return pattern.empty() ? nullptr : *pattern.get_first<T>(nOffset);
}

static void HookScreenPlacement()
{
    auto applyX = hook::pattern(szApplyXPattern);
    auto applyRect = hook::pattern(szApplyRectPattern);
    auto keyCatchers = hook::pattern(szKeyCatchersPattern);
    auto fillRect = hook::pattern(szFillRectPattern);
    pClientState = Operand<const int32_t*>(szClientStatePattern, 1);

    if (applyX.empty() || applyRect.empty() || keyCatchers.empty() || fillRect.empty() || !pClientState)
        return LogWarn("Ultrawide: screen placement not found, menus are stretched");

    pKeyCatchers = *keyCatchers.get_first<const int32_t*>(2);
    pPlacement = *applyX.get_first<const uint8_t*>(nFullScaleOperand) - nPlacementFullScaleX;

    ApplyXHook = safetyhook::create_mid(applyX.get_first(), [](SafetyHookContext& ctx)
    {
        HoldToWidescreen(reinterpret_cast<float*>(ctx.eax), nullptr, nullptr);
    });

    ApplyRectHook = safetyhook::create_mid(applyRect.get_first(), [](SafetyHookContext& ctx)
    {
        HoldToWidescreen(reinterpret_cast<float*>(ctx.ecx), reinterpret_cast<float*>(ctx.eax),
            reinterpret_cast<const float*>(ctx.edx));
    });

    ppWhite = *fillRect.get_first<void**>(nWhiteOperand);
    ppStretchPic = *fillRect.get_first<StretchPic_t*>(nStretchPicOperand);
    UiRefreshHook = safetyhook::create_mid(keyCatchers.get_first(nUiRefreshCall), DrawSideBars);
}

class Ultrawide
{
public:
    Ultrawide()
    {
        OverlordFix::onInitEvent() += []()
        {
            HookScreenPlacement();
        };

        OverlordFix::onVidConfigEvent() += []()
        {
            ApplyAspect();
        };
    }
} Ultrawide;
