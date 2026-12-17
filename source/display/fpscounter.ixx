module;

#include <common.hxx>
#include <cstdio>

export module fpscounter;

import common;
import engine;
import settings;

// SCR_UpdateScreen, at the renderer's end frame call after the menus and the console are drawn.
static constexpr auto szUpdateScreenPattern = "E8 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? FF 15 ? ? ? ? FF D6 5E C3";
static constexpr ptrdiff_t nEndFrame = 16;

// UI_DrawText reads the text scale slot of the renderer's exports. The others are placed from it.
static constexpr auto szDrawTextPattern = "83 EC 18 8B 44 24 2C 50 56 FF 15 ? ? ? ? D9 54 24 10";
static constexpr ptrdiff_t nTextScaleOperand = 11;
static constexpr ptrdiff_t nRegisterMaterialSlot = -0x118;
static constexpr ptrdiff_t nDrawPicSlot = -0x7C;
static constexpr ptrdiff_t nTextWidthSlot = 0x04;
static constexpr ptrdiff_t nDrawTextSlot = 0x0C;

// UI_GetFontHandle, font enum in EAX: picks the HUD font for a size, and reads scaleVirtualToReal.y.
static constexpr auto szFontHandlePattern = "83 F8 02 75 06 A1 ? ? ? ? C3 83 F8 03 74 5B 83 F8 05";
static constexpr ptrdiff_t nScaleOperand = 0x20;
static constexpr int32_t nFontNormal = 1;

// How the menus register their backgrounds: a flat picture, its memory counted as the UI's.
static constexpr int32_t nLoadFlat = 0x30;
static constexpr int32_t nMemoryUi = 3;

// As the recomps, on a frame 480 high. Text scale 1 is 48 of those.
static constexpr float fCounterSize = 15.0f;
static constexpr float fMargin = 8.0f;
static constexpr float fScaleUnit = 48.0f;

static constexpr float aWhite[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static constexpr float aBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

using TextScale_t = float(__cdecl*)(void* pFont, float fScale);
using TextWidth_t = int32_t(__cdecl*)(const char* szText, int32_t nMaxChars, void* pFont);
using DrawText_t = void(__cdecl*)(const char* szText, int32_t nMaxChars, void* pFont, float fX, float fY,
    float fScaleX, float fScaleY, const float* pColor, int32_t nStyle);
using RegisterMaterial_t = void*(__cdecl*)(const char* szName, int32_t nLoad, int32_t nMemory);
using DrawPic_t = void(__cdecl*)(float fX, float fY, float fWidth, float fHeight, float fS0, float fT0, float fS1,
    float fT1, const float* pColor, void* pMaterial);

static TextScale_t* ppTextScale = nullptr;
static TextWidth_t* ppTextWidth = nullptr;
static DrawText_t* ppDrawText = nullptr;
static DrawPic_t* ppDrawPic = nullptr;
static RegisterMaterial_t* ppRegisterMaterial = nullptr;
static void* pFontHandle = nullptr;
static const float* pScaleY = nullptr;

static void* FontHandle(float fScale)
{
    void* pFont = nullptr;
    auto* pFunction = pFontHandle;
    __asm
    {
        push fScale
        mov eax, nFontNormal
        call pFunction
        add esp, 4
        mov pFont, eax
    }
    return pFont;
}

// Frames over the last half second, so the number holds still long enough to read.
static float FrameRate()
{
    static LARGE_INTEGER frequency{}, start{};
    static int32_t nFrames = 0;
    static float fFps = 0.0f;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!frequency.QuadPart)
    {
        QueryPerformanceFrequency(&frequency);
        start = now;
    }

    nFrames++;
    const auto fElapsed = static_cast<float>(now.QuadPart - start.QuadPart) / frequency.QuadPart;
    if (fElapsed >= 0.5f)
    {
        fFps = nFrames / fElapsed;
        nFrames = 0;
        start = now;
    }

    return fFps;
}

// These draw on a frame 480 high from the screen's top left, as wide as the screen's shape makes it.
// Only from onOverlayEvent.
export float HudWidth()
{
    const auto* pConfig = RendererVidConfig();
    return pConfig && *pScaleY > 0.0f ? pConfig->nWidth / *pScaleY : 640.0f;
}

export float HudTextWidth(const char* szText, float fSize)
{
    const auto fScale = fSize / fScaleUnit;
    auto* pFont = FontHandle(fScale);
    return pFont ? (*ppTextWidth)(szText, 0, pFont) * (*ppTextScale)(pFont, fScale) : 0.0f;
}

// One of the game's materials by name, looked up each time as vid_restart loads them anew.
export void DrawHudPic(const char* szMaterial, float fX, float fY, float fWidth, float fHeight, float fAlpha)
{
    const float aColor[4] = { 1.0f, 1.0f, 1.0f, fAlpha };
    const auto fUnit = *pScaleY;
    auto* pMaterial = (*ppRegisterMaterial)(szMaterial, nLoadFlat, nMemoryUi);
    (*ppDrawPic)(fX * fUnit, fY * fUnit, fWidth * fUnit, fHeight * fUnit, 0, 0, 1, 1, aColor, pMaterial);
}

// HUD font text, its top left at x, y. White without a color.
export void DrawHudText(const char* szText, float fX, float fY, bool bShadow, float fSize = fCounterSize,
    const float* pColor = nullptr)
{
    if (!*ppDrawText)
        return;

    const auto fScale = fSize / fScaleUnit;
    auto* pFont = FontHandle(fScale);
    if (!pFont)
        return;

    const auto fUnit = *pScaleY;
    const auto fTextScale = (*ppTextScale)(pFont, fScale) * fUnit;
    const auto fLeft = fX * fUnit;
    const auto fBaseline = (fY + fSize) * fUnit;

    if (bShadow)
        (*ppDrawText)(szText, INT32_MAX, pFont, fLeft + fUnit, fBaseline + fUnit, fTextScale, fTextScale, aBlack, 0);
    (*ppDrawText)(szText, INT32_MAX, pFont, fLeft, fBaseline, fTextScale, fTextScale, pColor ? pColor : aWhite, 0);
}

static void EndFrame_Hook(SafetyHookContext&)
{
    const auto fFps = FrameRate();
    if (OverlordFixSettings.GetInt(PREF_FPSCOUNTER))
    {
        char szText[32];
        std::snprintf(szText, sizeof(szText), "FPS: %.1f", fFps);
        DrawHudText(szText, fMargin, fMargin, true);
    }

    OverlordFix::onOverlayEvent().executeAll();
}

static SafetyHookMid EndFrameHook{};

class FpsCounter
{
public:
    FpsCounter()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto updateScreen = hook::pattern(szUpdateScreenPattern);
            auto drawText = hook::pattern(szDrawTextPattern);
            auto fontHandle = hook::pattern(szFontHandlePattern);
            if (updateScreen.empty() || drawText.empty() || fontHandle.empty())
                return;

            ppTextScale = *drawText.get_first<TextScale_t*>(nTextScaleOperand);
            auto* pSlots = reinterpret_cast<uint8_t*>(ppTextScale);
            ppRegisterMaterial = reinterpret_cast<RegisterMaterial_t*>(pSlots + nRegisterMaterialSlot);
            ppDrawPic = reinterpret_cast<DrawPic_t*>(pSlots + nDrawPicSlot);
            ppTextWidth = reinterpret_cast<TextWidth_t*>(pSlots + nTextWidthSlot);
            ppDrawText = reinterpret_cast<DrawText_t*>(pSlots + nDrawTextSlot);
            pFontHandle = fontHandle.get_first();
            pScaleY = *fontHandle.get_first<const float*>(nScaleOperand);
            EndFrameHook = safetyhook::create_mid(updateScreen.get_first(nEndFrame), EndFrame_Hook);
        };
    }
} FpsCounter;
