module;

#include <common.hxx>
#include <chrono>

export module achievementpopup;

import achievementlist;
import achievements;
import common;
import fpscounter;
import settings;

// A new achievement at the top of the screen, one at a time, on the background of the game's own pop up menus.

using Color = std::array<float, 4>;
using Clock = std::chrono::steady_clock;

// SCR_DrawScreenField reads the client state.
static constexpr auto szClientStatePattern = "A1 ? ? ? ? 83 F8 05 75 18 6A 00 6A 00 68";
static constexpr int32_t nStateLoading = 2;

static constexpr float fShowSeconds = 7.0f;
static constexpr float fFadeSeconds = 0.5f;

// The first frame after a level load comes seconds after the last one, so none counts for more than this.
static constexpr float fMaxFrameSeconds = 0.1f;

// On a frame 480 high.
static constexpr float fTop = 18.0f;
static constexpr float fPadding = 7.5f;
static constexpr float fLineGap = 4.5f;

// The stock pop ups are 235 wide and their background 535, fading out at the sides.
static constexpr float fBackgroundScale = 535.0f / 235.0f;

struct Line
{
    const char* szText;
    float fSize;
    Color color;
};

static constexpr float fTitleSize = 12.0f;
static constexpr float fNameSize = 15.0f;
static constexpr float fDescriptionSize = 10.5f;
static constexpr Color TitleColor{ 0.96f, 0.66f, 0.04f, 0.9f };
static constexpr Color NameColor{ 1.0f, 1.0f, 1.0f, 1.0f };
static constexpr Color DescriptionColor{ 0.9f, 0.9f, 0.9f, 1.0f };

static const int32_t* pClientState = nullptr;
static const Achievement* pShown = nullptr;
static float fAge = 0.0f;

static void DrawLineCentered(const Line& line, float fY, float fAlpha)
{
    auto color = line.color;
    color[3] *= fAlpha;
    const auto fX = (HudWidth() - HudTextWidth(line.szText, line.fSize)) / 2;
    DrawHudText(line.szText, fX, fY, false, line.fSize, color.data());
}

static void DrawPopup(const Achievement& achievement, float fAlpha)
{
    const auto& text = TextOf(achievement);
    const Line title{ UnlockedTitle(), fTitleSize, TitleColor };
    const Line name{ text.szName, fNameSize, NameColor };
    const Line description{ text.szDescription, fDescriptionSize, DescriptionColor };
    const auto fNameY = fTop + title.fSize + fLineGap;
    const auto fDescriptionY = fNameY + name.fSize + fLineGap;

    const auto fNameWidth = HudTextWidth(name.szText, name.fSize);
    const auto fTextWidth = (std::max)(fNameWidth, HudTextWidth(description.szText, description.fSize));
    const auto fWidth = fTextWidth * fBackgroundScale;
    const auto fHeight = fDescriptionY + description.fSize - fTop + 2 * fPadding;
    DrawHudPic("popmenu_bg", (HudWidth() - fWidth) / 2, fTop - fPadding, fWidth, fHeight, fAlpha);

    DrawLineCentered(title, fTop, fAlpha);
    DrawLineCentered(name, fNameY, fAlpha);
    DrawLineCentered(description, fDescriptionY, fAlpha);
}

static float FrameSeconds()
{
    static auto last = Clock::now();
    const auto now = Clock::now();
    const std::chrono::duration<float> elapsed = now - last;
    last = now;
    return (std::min)(elapsed.count(), fMaxFrameSeconds);
}

static void Show(const Achievement* pAchievement)
{
    pShown = pAchievement;
    fAge = 0.0f;
}

static void Update()
{
    // An unlock ends the level. Its popup waits out the load, when no material can be looked up.
    if (!pClientState || *pClientState == nStateLoading)
        return;

    fAge += FrameSeconds();
    if (!pShown || fAge >= fShowSeconds)
        Show(TakeUnlocked());

    // Off, an unlock is dropped instead of waiting for the setting to come back on.
    if (!OverlordFixSettings.GetInt(PREF_ACHIEVEMENTNOTIFICATION))
        pShown = nullptr;

    if (pShown)
        DrawPopup(*pShown, std::clamp((std::min)(fAge, fShowSeconds - fAge) / fFadeSeconds, 0.0f, 1.0f));
}

class AchievementPopup
{
public:
    AchievementPopup()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto clientState = hook::pattern(szClientStatePattern);
            if (!clientState.empty())
                pClientState = *clientState.get_first<const int32_t*>(1);
        };

        OverlordFix::onOverlayEvent() += Update;
    }
} AchievementPopup;
