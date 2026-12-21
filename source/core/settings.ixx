module;

#include <common.hxx>
#include <FileWatch.hpp>
#include <variant>
#include <fstream>

export module settings;

import common;
import logging;

export enum Pref
{
    PREF_SKIPINTRO,
    PREF_PAUSEONFOCUSLOSS,
    PREF_ACHIEVEMENTNOTIFICATION,
    PREF_LARGEADDRESSAWARE,
    PREF_ANISOTROPICFILTERING,
    PREF_MSAA,
    PREF_SMAA,
    PREF_CONSOLEGAMMA,
    PREF_SSAO,
    PREF_DRAWDISTANCE,
    PREF_OBJECTIVEGLOW,
    PREF_DISPLAYMODE,
    PREF_INTERNALRESOLUTIONX,
    PREF_INTERNALRESOLUTIONY,
    PREF_SCALINGFILTER,
    PREF_MAXFRAMERATE,
    PREF_FPSCOUNTER,
    PREF_HUDSCALE,
    PREF_HITINDICATOR,
    PREF_FIELDOFVIEW,
    PREF_VIEWMODELFIELDOFVIEW,
    PREF_STICKLAYOUT,
    PREF_BUTTONLAYOUT,
    PREF_LOOKSENSITIVITY,
    PREF_LOOKACCELERATION,
    PREF_INVERTXAXIS,
    PREF_INVERTYAXIS,
    PREF_VIBRATION,
    PREF_AIMASSIST,

    COUNT,
};

// The watcher fires while SaveIniValues is still writing the file, and a read of the half written file
// puts every setting after the write position back to its default, the field of view among them.
std::mutex mutexIni;

// 0 is off and anything else is held to the supported range.
static int32_t SizeOrOff(int32_t nSize, int32_t nMin)
{
    return nSize <= 0 ? 0 : std::clamp(nSize, nMin, 8192);
}

export class CSettings
{
private:
    using PrefValue = std::variant<int32_t, float>;

    static inline std::array<PrefValue, static_cast<size_t>(Pref::COUNT)> mPrefs;

    static void OnIniChanged(const std::string&, const filewatch::Event change_type)
    {
        if (change_type != filewatch::Event::modified)
            return;

        std::scoped_lock lock(mutexIni);
        ReadIniSettings();
        OverlordFix::onIniFileChange().executeAll();
    }

public:
    static inline void ReadIniSettings()
    {
        CIniReader ini("");
        mPrefs[PREF_SKIPINTRO] = std::clamp(ini.ReadInteger("General", "SkipIntro", 1), 0, 1);
        mPrefs[PREF_PAUSEONFOCUSLOSS] = std::clamp(ini.ReadInteger("General", "PauseOnFocusLoss", 1), 0, 1);
        const auto nNotification = ini.ReadInteger("General", "AchievementNotification", 1);
        mPrefs[PREF_ACHIEVEMENTNOTIFICATION] = std::clamp(nNotification, 0, 1);
        mPrefs[PREF_LARGEADDRESSAWARE] = std::clamp(ini.ReadInteger("General", "LargeAddressAware", 1), 0, 1);
        mPrefs[PREF_MSAA] = std::clamp(ini.ReadInteger("Graphics", "MSAA", 0), 0, 8);
        mPrefs[PREF_SMAA] = std::clamp(ini.ReadInteger("Graphics", "SMAA", 0), 0, 1);
        mPrefs[PREF_ANISOTROPICFILTERING] = std::clamp(ini.ReadInteger("Graphics", "AnisotropicFiltering", 16), 0, 16);
        mPrefs[PREF_CONSOLEGAMMA] = std::clamp(ini.ReadInteger("Graphics", "ConsoleGamma", 0), 0, 2);
        mPrefs[PREF_SSAO] = std::clamp(ini.ReadInteger("Graphics", "SSAO", 0), 0, 1);
        mPrefs[PREF_DRAWDISTANCE] = std::clamp(ini.ReadInteger("Graphics", "DrawDistance", 1), 1, 8);
        mPrefs[PREF_OBJECTIVEGLOW] = std::clamp(ini.ReadInteger("Graphics", "ObjectiveGlow", 1), 0, 1);
        mPrefs[PREF_DISPLAYMODE] = std::clamp(ini.ReadInteger("Display", "DisplayMode", 2), 1, 3);
        mPrefs[PREF_INTERNALRESOLUTIONX] = SizeOrOff(ini.ReadInteger("Display", "InternalResolutionX", 0), 320);
        mPrefs[PREF_INTERNALRESOLUTIONY] = SizeOrOff(ini.ReadInteger("Display", "InternalResolutionY", 0), 240);
        mPrefs[PREF_SCALINGFILTER] = std::clamp(ini.ReadInteger("Display", "ScalingFilter", 1), 0, 1);
        mPrefs[PREF_MAXFRAMERATE] = (std::max)(ini.ReadInteger("Display", "MaxFrameRate", 1), 0);
        mPrefs[PREF_FPSCOUNTER] = std::clamp(ini.ReadInteger("Display", "FPSCounter", 0), 0, 1);
        mPrefs[PREF_HUDSCALE] = std::clamp(ini.ReadInteger("Display", "HudScale", 0), 0, 1);
        mPrefs[PREF_HITINDICATOR] = std::clamp(ini.ReadInteger("Display", "HitIndicator", 1), 0, 1);
        mPrefs[PREF_FIELDOFVIEW] = std::clamp(ini.ReadFloat("FieldOfView", "FieldOfView", 80.0f), 1.0f, 160.0f);
        const auto fViewmodelFov = ini.ReadFloat("FieldOfView", "ViewmodelFieldOfView", 80.0f);
        mPrefs[PREF_VIEWMODELFIELDOFVIEW] = std::clamp(fViewmodelFov, 1.0f, 160.0f);
        mPrefs[PREF_STICKLAYOUT] = std::clamp(ini.ReadInteger("Controller", "StickLayout", 0), 0, 1);
        mPrefs[PREF_BUTTONLAYOUT] = std::clamp(ini.ReadInteger("Controller", "ButtonLayout", 0), 0, 2);
        mPrefs[PREF_LOOKSENSITIVITY] = std::clamp(ini.ReadFloat("Controller", "LookSensitivity", 5.0f), 0.1f, 20.0f);
        mPrefs[PREF_LOOKACCELERATION] = std::clamp(ini.ReadInteger("Controller", "LookAcceleration", 1), 0, 1);
        mPrefs[PREF_INVERTXAXIS] = std::clamp(ini.ReadInteger("Controller", "InvertXAxis", 0), 0, 1);
        mPrefs[PREF_INVERTYAXIS] = std::clamp(ini.ReadInteger("Controller", "InvertYAxis", 0), 0, 1);
        mPrefs[PREF_VIBRATION] = std::clamp(ini.ReadInteger("Controller", "Vibration", 100), 0, 200);
        mPrefs[PREF_AIMASSIST] = std::clamp(ini.ReadInteger("Controller", "AimAssist", 1), 0, 1);

        static std::once_flag flag;
        std::call_once(flag, [&]()
        {
            if (std::filesystem::exists(ini.GetIniPath()))
            {
                static filewatch::FileWatch<std::string> watch(ini.GetIniPath().string(), OnIniChanged);
            }
        });
    }

public:
    int32_t GetInt(Pref name) { return std::get<int32_t>(mPrefs[name]); }
    float GetFloat(Pref name) { return std::get<float>(mPrefs[name]); }
    float GetNumber(Pref name)
    {
        return std::holds_alternative<float>(mPrefs[name]) ? GetFloat(name) : static_cast<float>(GetInt(name));
    }
} OverlordFixSettings;

// Reads a setting into a variable now and on every ini re-read; T covers atomics too.
export template<class T>
void BindBool(T& target, Pref pref)
{
    ApplyAndWatch([&target, pref]() { target = OverlordFixSettings.GetInt(pref) != 0; });
}

export template<class T>
void BindInt(T& target, Pref pref)
{
    ApplyAndWatch([&target, pref]() { target = OverlordFixSettings.GetInt(pref); });
}

export template<class T>
void BindFloat(T& target, Pref pref)
{
    ApplyAndWatch([&target, pref]() { target = OverlordFixSettings.GetFloat(pref); });
}

// Only the number is swapped, so the line keeps its comment.
static std::string WithValue(const std::string& line, size_t nEquals, const std::string& value)
{
    const auto nComment = line.find("//", nEquals);
    auto head = line.substr(0, nEquals + 1) + " " + value;

    if (nComment != std::string::npos)
    {
        head.resize((std::max)(head.size() + 1, nComment), ' ');
        head += line.substr(nComment);
    }

    return head;
}

// Keys are "Section/Key". Applied ahead of the file watcher, so a vid_restart right after already sees them.
export void SaveIniValues(const std::map<std::string, std::string>& changes)
{
    std::scoped_lock lock(mutexIni);
    const auto path = CIniReader("").GetIniPath();
    std::ifstream in(path);
    if (!in)
        return LogWarn("Settings: {} could not be read", path.string());

    std::vector<std::string> aLines;
    std::string line, section;

    while (std::getline(in, line))
    {
        const auto nEquals = line.find('=');

        if (line.starts_with('['))
            section = line.substr(1, line.find(']') - 1);
        else if (nEquals != std::string::npos)
        {
            auto key = line.substr(0, nEquals);
            key.erase(key.find_last_not_of(" \t") + 1);

            if (const auto it = changes.find(section + "/" + key); it != changes.end())
                line = WithValue(line, nEquals, it->second);
        }

        aLines.push_back(line);
    }

    in.close();

    std::ofstream out(path, std::ios::trunc);
    for (const auto& l : aLines)
        out << l << '\n';
    out.close();

    OverlordFixSettings.ReadIniSettings();
    OverlordFix::onIniFileChange().executeAll();
}
