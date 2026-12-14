module;

#include <common.hxx>
#include <cstdio>

export module fpscounter;

import common;
import settings;

// SCR_UpdateScreen, at the renderer's end frame call after the menus and the console are drawn.
static constexpr auto szUpdateScreenPattern = "E8 ? ? ? ? FF 15 ? ? ? ? E8 ? ? ? ? FF 15 ? ? ? ? FF D6 5E C3";
static constexpr ptrdiff_t nEndFrame = 16;

// UI_DrawText reads the text scale slot of the renderer's exports; draw text is three slots on.
static constexpr auto szDrawTextPattern = "83 EC 18 8B 44 24 2C 50 56 FF 15 ? ? ? ? D9 54 24 10";
static constexpr ptrdiff_t nTextScaleOperand = 11;
static constexpr ptrdiff_t nDrawTextSlot = 12;

// UI_GetFontHandle, font enum in EAX: picks the HUD font for a size, and reads scaleVirtualToReal.y.
static constexpr auto szFontHandlePattern = "83 F8 02 75 06 A1 ? ? ? ? C3 83 F8 03 74 5B 83 F8 05";
static constexpr ptrdiff_t nScaleOperand = 0x20;
static constexpr int32_t nFontNormal = 1;

// As the recomps, on a frame 480 high. Text scale 1 is 48 of those.
static constexpr float fSize = 15.0f;
static constexpr float fMargin = 8.0f;
static constexpr float fScaleUnit = 48.0f;

static constexpr float aWhite[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static constexpr float aBlack[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

using TextScale_t = float(__cdecl*)(void* pFont, float fScale);
using DrawText_t = void(__cdecl*)(const char* szText, int32_t nMaxChars, void* pFont, float fX, float fY,
    float fScaleX, float fScaleY, const float* pColor, int32_t nStyle);

static TextScale_t* ppTextScale = nullptr;
static DrawText_t* ppDrawText = nullptr;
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

// HUD font text at the recomps' size, its top left at x, y on a frame 480 high from the screen's top left.
// Only from onOverlayEvent.
export void DrawHudText(const char* szText, float fX, float fY, bool bShadow)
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
    (*ppDrawText)(szText, INT32_MAX, pFont, fLeft, fBaseline, fTextScale, fTextScale, aWhite, 0);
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
            ppDrawText = reinterpret_cast<DrawText_t*>(reinterpret_cast<uint8_t*>(ppTextScale) + nDrawTextSlot);
            pFontHandle = fontHandle.get_first();
            pScaleY = *fontHandle.get_first<const float*>(nScaleOperand);
            EndFrameHook = safetyhook::create_mid(updateScreen.get_first(nEndFrame), EndFrame_Hook);
        };
    }
} FpsCounter;
