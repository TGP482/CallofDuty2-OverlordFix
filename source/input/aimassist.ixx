module;

#include <common.hxx>
#include <cfloat>
#include <optional>
#include <vector>

export module aimassist;

import common;
import engine;
import logging;
import settings;

// The Xbox 360 version's stick look and aim assist (COD2default.xex 0x82472108), rebuilt on the PC game's
// own data: turn rates that follow the zoom, slowdown over a target, lock on that turns with a moving
// target, auto aim on aiming down the sight, and strafe compensation. The game builds its target list on
// the server side and the view code reads it the next frame; both run in this one process, so the list is
// built from the entities each frame.
// PC and 360 share the gentity, playerState and cg_t layouts, so the offsets below are the 360's.

// CG_GetViewFov: pm_flags, the offhand and current weapon, and the weapon def table.
static constexpr auto szViewFovPattern = "51 A1 ? ? ? ? A9 00 00 02 00 74 07 E8 ? ? ? ? EB 0E A8 10 A1 ? ? ? ? "
    "75 05 A1 ? ? ? ? 8B 0C 85";
static constexpr ptrdiff_t nPmFlagsOperand = 2;
static constexpr ptrdiff_t nOffhandOperand = 23;
static constexpr ptrdiff_t nWeaponOperand = 30;
static constexpr ptrdiff_t nWeaponDefsOperand = 37;

// CG_CalcFov hands cg.refdef.vieworg to the shellshock check.
static constexpr auto szCalcFovPattern = "6A 20 6A FF D8 0D ? ? ? ? 68 ? ? ? ? D9 F2";
static constexpr ptrdiff_t nViewOriginOperand = 11;

// CM_BoxSightTrace(hitNum, start, end, mins, maxs, model, mask), nonzero when blocked.
static constexpr auto szSightTracePattern = "A1 ? ? ? ? 81 EC E0 00 00 00 53 55 8B 2D ? ? ? ? 56 57 "
    "8B BC 24 08 01 00 00";

// G_Spawn's load of level.gentities.
static constexpr auto szEntitiesPattern = "8B 0D ? ? ? ? 8B F0 69 F6 FC 01 00 00 03 F1";

// playerState_t, from pm_flags.
namespace ps
{
    constexpr ptrdiff_t nVelocity = 0x14;
    constexpr ptrdiff_t nWeaponFlags = 0x70;
    constexpr ptrdiff_t nWeaponState = 0xA8;
    constexpr ptrdiff_t nWeaponPosFrac = 0xAC;
    constexpr ptrdiff_t nAmmo = 0x10C;
    constexpr ptrdiff_t nAmmoClip = 0x30C;

    constexpr uint32_t nFlagOffhand = 0x10;
    constexpr uint32_t nFlagBinoculars = 0x20000;
    constexpr uint32_t nWeaponFlagsMounted = 0x20300;
}

// cg.refdef, from its vieworg.
namespace refdef
{
    constexpr ptrdiff_t nFovX = -0x08;
    constexpr ptrdiff_t nFovY = -0x04;
    constexpr ptrdiff_t nViewAngles = 0x40;
}

// WeaponDef.
namespace weapon
{
    constexpr ptrdiff_t nInternalName = 0x000;
    constexpr ptrdiff_t nAmmoIndex = 0x1C8;
    constexpr ptrdiff_t nClipIndex = 0x1D0;
    constexpr ptrdiff_t nAutoAimRange = 0x24C;
    constexpr ptrdiff_t nSlowdownRange = 0x250;
    constexpr ptrdiff_t nSlowdownRangeAds = 0x254;
    constexpr ptrdiff_t nLockonRange = 0x258;
    constexpr ptrdiff_t nLockonRangeAds = 0x25C;
}

// gentity_t, actor_t and sentient_t.
namespace ent
{
    constexpr size_t nSize = 0x1FC;
    constexpr int32_t nCount = 1024;

    constexpr ptrdiff_t nType = 0x00;
    constexpr ptrdiff_t nFlags = 0x10;
    constexpr ptrdiff_t nParent = 0x80;
    constexpr ptrdiff_t nLinked = 0xA0;
    constexpr ptrdiff_t nInUse = 0xA4;
    constexpr ptrdiff_t nMins = 0xA8;
    constexpr ptrdiff_t nMaxs = 0xB4;
    constexpr ptrdiff_t nOrigin = 0xDC;
    constexpr ptrdiff_t nAngles = 0xE8;
    constexpr ptrdiff_t nActor = 0x100;
    constexpr ptrdiff_t nHealth = 0x13C;

    constexpr uint8_t nTypeActor = 9;
    constexpr uint32_t nFlagAimAssist = 0x800;
    constexpr int32_t nNoParent = 0xFFFFFF;

    // Actor_UpdateEyeInformation keeps tag_eye here.
    constexpr ptrdiff_t nActorSentient = 0x04;
    constexpr ptrdiff_t nActorEye = 0x174;
    constexpr ptrdiff_t nSentientTeam = 0x04;
    constexpr int32_t nTeamAxis = 1;
}

// aim_* dvars as COD2default.xex registers them, regions in 640x480 virtual pixels.
namespace tune
{
    // Degrees a second. Yaw ramps up to its fast rate near the stick's edge.
    constexpr float fTurnPitch = 60.0f;
    constexpr float fTurnPitchAds = 55.0f;
    constexpr float fTurnYaw = 80.0f;
    constexpr float fTurnYawAds = 65.0f;
    constexpr float fRampYaw = 260.0f;
    constexpr float fRampYawAds = 65.0f;
    constexpr float fRampYawMin = 0.65f;
    constexpr float fRampYawMax = 0.9f;
    constexpr float fRampYawUp = 540.0f;
    constexpr float fRampYawDown = 720.0f;

    constexpr float fSlowdownWidth = 120.0f;
    constexpr float fSlowdownHeight = 90.0f;
    constexpr float fSlowdownPitch = 0.5f;
    constexpr float fSlowdownPitchAds = 0.5f;
    constexpr float fSlowdownYaw = 0.4f;
    constexpr float fSlowdownYawAds = 0.5f;
    constexpr float fSlowdownLerp = 20.0f;

    constexpr float fAutoAimWidth = 160.0f;
    constexpr float fAutoAimHeight = 120.0f;
    constexpr float fAutoAimLerp = 40.0f;
    constexpr float fAutoAimDone = 0.1f;

    constexpr float fLockonWidth = 120.0f;
    constexpr float fLockonHeight = 90.0f;
    constexpr float fLockonDeflection = 0.05f;
    constexpr float fLockonStrength = 0.6f;

    constexpr float fStrafeWidth = 120.0f;
    constexpr float fStrafeHeight = 90.0f;
    constexpr float fStrafeStrength = 0.5f;

    constexpr float fNonVisibleSeconds = 0.4f;
    constexpr float fCloseDistance = 64.0f;
    constexpr float fSentientRadius = 10.0f;

    // AimAssist_UpdateScreenTargets measures how much of a target covers 80 pixels of a 1280x720 screen.
    constexpr float fCentreX = 80.0f / 1280.0f;
    constexpr float fCentreY = 80.0f / 720.0f;

    constexpr int32_t nMaxTargets = 64;
}

// Heights off tag_eye for the 360's tags: j_helmet tops the box, j_neck and j_head are what it traces
// to, j_spine4 is the far aim point. The PC game keeps only the eye.
namespace tag
{
    constexpr float fHelmet = 4.0f;
    constexpr float fNeck = -4.0f;
    constexpr float fSpine4 = -12.0f;
    constexpr float fUpperBody = -24.0f;
}

// Weapon states that keep auto aim from starting: reloading, switching and their kin.
static constexpr int32_t aBusyWeaponStates[] = { 5, 6, 7, 8, 9 };

static constexpr uint32_t nSightMask = 0x280C023;
static constexpr float fFarTrace = 8192.0f;
static constexpr float fPi = 3.14159265f;
static constexpr float fDegToRad = fPi / 180.0f;
static constexpr float fVelocityLerp = 8.0f;

// The axes are -1 to 1, positive turning down and left like the view angles.
export struct AimInput
{
    float fDelta;
    float fPitchAxis;
    float fYawAxis;
    float fSensitivity;
    bool bAdsHeld;
};

// Degrees to add this frame.
export struct AimResult
{
    float fPitch = 0.0f;
    float fYaw = 0.0f;
};

struct Vec3
{
    float x, y, z;
};

static Vec3 Add(const Vec3& a, const Vec3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 Sub(const Vec3& a, const Vec3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 Scale(const Vec3& a, float f) { return { a.x * f, a.y * f, a.z * f }; }
static float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Axis
{
    Vec3 forward;
    Vec3 left;
    Vec3 up;
};

static Axis AnglesToAxis(const float* pAngles)
{
    const auto fPitch = pAngles[0] * fDegToRad;
    const auto fYaw = pAngles[1] * fDegToRad;
    const auto fRoll = pAngles[2] * fDegToRad;
    const auto sp = std::sin(fPitch);
    const auto cp = std::cos(fPitch);
    const auto sy = std::sin(fYaw);
    const auto cy = std::cos(fYaw);
    const auto sr = std::sin(fRoll);
    const auto cr = std::cos(fRoll);

    Axis axis{};
    axis.forward = { cp * cy, cp * sy, -sp };
    axis.left = { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp };
    axis.up = { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp };
    return axis;
}

struct EngineState
{
    uint32_t* pPmFlags;
    int32_t* pOffhand;
    int32_t* pWeapon;
    uint8_t** ppWeaponDefs;
    float* pViewOrigin;
    uint8_t** ppEntities;
    void* pSightTrace;
};

static EngineState game{};

template<class T>
static T& Field(const void* pBase, ptrdiff_t nOffset)
{
    return *reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(pBase) + nOffset);
}

using SightTrace_t = int32_t(__cdecl*)(int32_t, const Vec3*, const Vec3*, const Vec3*, const Vec3*, int32_t, uint32_t);

static bool IsClear(const Vec3& start, const Vec3& end)
{
    static const Vec3 zero{};
    return reinterpret_cast<SightTrace_t>(game.pSightTrace)(0, &start, &end, &zero, &zero, 0, nSightMask) == 0;
}

// The view this frame, as the renderer draws it.
struct View
{
    Vec3 origin;
    Axis axis;
    float fTanHalfX;
    float fTanHalfY;
    float fZoom;
};

static View ReadView()
{
    const auto* pOrigin = game.pViewOrigin;
    const auto fFovX = Field<float>(pOrigin, refdef::nFovX);
    const auto fFovY = Field<float>(pOrigin, refdef::nFovY);
    const auto* pBaseFov = FindDvar("cg_fov");
    const auto fBaseFov = pBaseFov ? pBaseFov->fValue : fFovX;

    View view{};
    view.origin = { pOrigin[0], pOrigin[1], pOrigin[2] };
    view.axis = AnglesToAxis(&Field<float>(pOrigin, refdef::nViewAngles));
    view.fTanHalfX = std::tan(fFovX * 0.5f * fDegToRad);
    view.fTanHalfY = std::tan(fFovY * 0.5f * fDegToRad);
    view.fZoom = std::tan(fFovY * 0.5f * fDegToRad) / (std::tan(fBaseFov * 0.5f * fDegToRad) * 0.75f);
    return view;
}

// One entry of the server side aim target list.
struct AimTarget
{
    int32_t nEntity;
    const uint8_t* pEntity;
    bool bVisible;
    bool bOnCrosshair;
    bool bCanAutoAim;
    float fDistanceSq;
    Vec3 mins;
    Vec3 maxs;
    Vec3 velocity;
    Vec3 aimOffset;
};

// Projected onto the screen, with the regions it falls in.
struct ScreenTarget
{
    AimTarget target;
    float aRect[4];
    float fCrosshairDistance;
    float fCentreArea;
    Vec3 aimPoint;
    bool bSlowdown;
    bool bAutoAim;
    bool bLockon;
    bool bStrafe;
};

struct TargetMemory
{
    double fLastSeen = -1.0;
    Vec3 lastOrigin{};
    Vec3 velocity{};
};

static std::array<TargetMemory, ent::nCount> aMemory{};
static std::vector<AimTarget> aTargets;
static std::vector<ScreenTarget> aScreenTargets;
static double fClock = 0.0;

static uint8_t* WeaponDef()
{
    const auto nFlags = *game.pPmFlags;
    if (nFlags & ps::nFlagBinoculars)
        return nullptr;

    const auto nWeapon = (nFlags & ps::nFlagOffhand) ? *game.pOffhand : *game.pWeapon;
    return nWeapon > 0 ? game.ppWeaponDefs[nWeapon] : nullptr;
}

static float AdsFraction()
{
    if (!game.pPmFlags)
        return 0.0f;

    return std::clamp(Field<float>(game.pPmFlags, ps::nWeaponPosFrac), 0.0f, 1.0f);
}

// Hip and ADS values blend with the weapon's raise, as the 360 does every frame.
static float AdsLerp(float fHip, float fAds)
{
    return fHip + (fAds - fHip) * AdsFraction();
}

static float WeaponRange(ptrdiff_t nHip, ptrdiff_t nAds)
{
    const auto* pDef = WeaponDef();
    return pDef ? AdsLerp(Field<float>(pDef, nHip), Field<float>(pDef, nAds)) : 0.0f;
}

static Vec3 Origin(const uint8_t* pEntity)
{
    return Field<Vec3>(pEntity, ent::nOrigin);
}

static const uint8_t* Actor(const uint8_t* pEntity)
{
    const auto bActor = Field<uint8_t>(pEntity, ent::nType) == ent::nTypeActor;
    return bActor ? Field<uint8_t*>(pEntity, ent::nActor) : nullptr;
}

// Eye height over the origin; the eye is only filled in once the actor has looked around.
static float EyeHeight(const uint8_t* pEntity)
{
    const auto* pActor = Actor(pEntity);
    const auto fEye = pActor ? Field<Vec3>(pActor, ent::nActorEye).z - Origin(pEntity).z : 0.0f;
    return fEye > 0.0f && fEye < 80.0f ? fEye : 60.0f;
}

static Vec3 TagPoint(const uint8_t* pEntity, float fBelowEye)
{
    auto point = Origin(pEntity);
    point.z += EyeHeight(pEntity) + fBelowEye;
    return point;
}

static bool IsLiveAxisActor(const uint8_t* pEntity)
{
    const auto* pActor = Actor(pEntity);
    if (!pActor || Field<int32_t>(pEntity, ent::nHealth) <= 0)
        return false;

    const auto* pSentient = Field<uint8_t*>(pActor, ent::nActorSentient);
    return pSentient && Field<int32_t>(pSentient, ent::nSentientTeam) == ent::nTeamAxis;
}

// AimTarget_IsTargetValid: live axis AI, or a script's enableaimassist entity, not behind the player.
static bool IsValidTarget(const uint8_t* pEntity, const View& view)
{
    if (!Field<uint8_t>(pEntity, ent::nInUse) || !Field<uint8_t>(pEntity, ent::nLinked))
        return false;

    const auto bScripted = (Field<uint32_t>(pEntity, ent::nFlags) & ent::nFlagAimAssist) != 0
        && Field<int32_t>(pEntity, ent::nParent) == ent::nNoParent;
    if (!IsLiveAxisActor(pEntity) && !bScripted)
        return false;

    const auto fAhead = Dot(Sub(Origin(pEntity), view.origin), view.axis.forward);
    return fAhead + tune::fSentientRadius >= 0.0f;
}

static void ReadBounds(const uint8_t* pEntity, AimTarget& target)
{
    if (Actor(pEntity))
    {
        target.mins = { -tune::fSentientRadius, -tune::fSentientRadius, 0.0f };
        target.maxs = { tune::fSentientRadius, tune::fSentientRadius, EyeHeight(pEntity) + tag::fHelmet };
        return;
    }

    target.mins = Field<Vec3>(pEntity, ent::nMins);
    target.maxs = Field<Vec3>(pEntity, ent::nMaxs);
}

static Vec3 BoundsCentre(const uint8_t* pEntity)
{
    const auto mins = Field<Vec3>(pEntity, ent::nMins);
    const auto maxs = Field<Vec3>(pEntity, ent::nMaxs);
    return Add(Origin(pEntity), Scale(Add(mins, maxs), 0.5f));
}

// AI are seen at j_head, anything else at its middle.
static bool IsVisible(const uint8_t* pEntity, const View& view)
{
    const auto point = Actor(pEntity) ? TagPoint(pEntity, 0.0f) : BoundsCentre(pEntity);
    return IsClear(view.origin, point);
}

// The part the 360 counts as on target: head, neck and upper torso for AI, the whole box otherwise.
struct UpperBody
{
    Vec3 bottom;
    Vec3 top;
    float fRadius;
};

static UpperBody ReadUpperBody(const uint8_t* pEntity)
{
    if (Actor(pEntity))
        return { TagPoint(pEntity, tag::fUpperBody), TagPoint(pEntity, tag::fHelmet), tune::fSentientRadius };

    const auto origin = Origin(pEntity);
    const auto mins = Field<Vec3>(pEntity, ent::nMins);
    const auto maxs = Field<Vec3>(pEntity, ent::nMaxs);
    return { Add(origin, mins), Add(origin, maxs), (maxs.x - mins.x) * 0.5f };
}

// The 360 traces along the view and checks what it hits.
static bool IsOnCrosshair(const uint8_t* pEntity, const View& view)
{
    const auto body = ReadUpperBody(pEntity);
    const auto centre = Scale(Add(body.bottom, body.top), 0.5f);
    const auto fAhead = Dot(Sub(centre, view.origin), view.axis.forward);
    if (fAhead <= 0.0f || fAhead > fFarTrace)
        return false;

    const auto onRay = Add(view.origin, Scale(view.axis.forward, fAhead));
    const auto off = Sub(onRay, centre);
    const auto bInside = std::hypot(off.x, off.y) <= body.fRadius && onRay.z >= body.bottom.z && onRay.z <= body.top.z;
    return bInside && IsClear(view.origin, onRay);
}

// The PC weapon files leave autoAimRange at 0 on every gun, so nothing could snap; these are the
// values the 360's common.ff gives the same weapons.
struct ConsoleRange
{
    const char* szWeapon;
    float fRange;
};

static constexpr ConsoleRange aConsoleAutoAimRanges[] =
{
    { "bar", 1600.0f }, { "bren", 1600.0f }, { "enfield", 1600.0f }, { "g43", 1600.0f },
    { "kar98k", 1600.0f }, { "m1carbine", 1600.0f }, { "m1garand", 1600.0f }, { "mosin_nagant", 1600.0f },
    { "mp44", 1600.0f }, { "svt40", 1600.0f },
    { "mp40", 1200.0f }, { "pps42", 1200.0f }, { "ppsh", 1200.0f }, { "sten", 1200.0f },
    { "thompson", 1200.0f }, { "thompson_latewar", 1200.0f },
    { "colt", 500.0f }, { "luger", 500.0f }, { "tt30", 500.0f }, { "webley", 500.0f },
};

static float AutoAimRange(const uint8_t* pDef)
{
    const auto* szName = Field<const char*>(pDef, weapon::nInternalName);
    for (const auto& console : aConsoleAutoAimRanges)
    {
        if (szName && std::strcmp(szName, console.szWeapon) == 0)
            return console.fRange;
    }

    return Field<float>(pDef, weapon::nAutoAimRange);
}

static bool CanAutoAim(const uint8_t* pEntity, const View& view, float fDistanceSq)
{
    const auto* pDef = WeaponDef();
    const auto fRange = pDef ? AutoAimRange(pDef) : 0.0f;
    if (fDistanceSq > fRange * fRange)
        return false;

    return !Actor(pEntity) || IsClear(view.origin, TagPoint(pEntity, tag::fNeck));
}

// Movement between frames, smoothed: the server moves AI in steps, so the raw difference spikes.
static Vec3 UpdateVelocity(TargetMemory& memory, const Vec3& origin, float fDelta)
{
    const auto step = Scale(Sub(origin, memory.lastOrigin), 1.0f / fDelta);
    const auto fBlend = (std::min)(fVelocityLerp * fDelta, 1.0f);
    memory.velocity = Add(memory.velocity, Scale(Sub(step, memory.velocity), fBlend));
    memory.lastOrigin = origin;
    return memory.velocity;
}

static std::optional<AimTarget> MakeTarget(int32_t nEntity, const uint8_t* pEntity, const View& view, float fDelta)
{
    auto& memory = aMemory[nEntity];
    const auto bWasTracked = memory.fLastSeen >= 0.0;
    const auto origin = Origin(pEntity);

    if (!IsValidTarget(pEntity, view))
    {
        memory = {};
        return std::nullopt;
    }

    const auto bVisible = IsVisible(pEntity, view);
    if (bVisible)
        memory.fLastSeen = fClock;
    else if (!bWasTracked || fClock - memory.fLastSeen > tune::fNonVisibleSeconds)
    {
        memory = {};
        return std::nullopt;
    }

    if (!bWasTracked)
        memory.lastOrigin = origin;

    AimTarget target{};
    target.nEntity = nEntity;
    target.pEntity = pEntity;
    target.bVisible = bVisible;
    const auto toTarget = Sub(origin, view.origin);
    target.fDistanceSq = Dot(toTarget, toTarget);
    target.bOnCrosshair = IsOnCrosshair(pEntity, view);
    target.bCanAutoAim = CanAutoAim(pEntity, view, target.fDistanceSq);
    target.velocity = UpdateVelocity(memory, origin, fDelta);
    ReadBounds(pEntity, target);

    const auto bClose = target.fDistanceSq < tune::fCloseDistance * tune::fCloseDistance;
    const auto aimPoint = Actor(pEntity) ? TagPoint(pEntity, bClose ? 0.0f : tag::fSpine4) : BoundsCentre(pEntity);
    target.aimOffset = Sub(aimPoint, origin);
    return target;
}

// Nearest first, as AimTarget_AddTargetToList keeps it.
static void UpdateTargets(const View& view, float fDelta)
{
    aTargets.clear();
    auto* pEntities = *game.ppEntities;

    for (int32_t i = 1; i < ent::nCount; i++)
    {
        if (auto target = MakeTarget(i, pEntities + i * ent::nSize, view, fDelta))
            aTargets.push_back(*target);
    }

    const auto Nearer = [](const AimTarget& a, const AimTarget& b) { return a.fDistanceSq < b.fDistanceSq; };
    std::sort(aTargets.begin(), aTargets.end(), Nearer);
    if (aTargets.size() > tune::nMaxTargets)
        aTargets.resize(tune::nMaxTargets);
}

// A world point to normalised device coordinates, false when it is behind the eye.
static bool Project(const View& view, const Vec3& point, float& fX, float& fY)
{
    const auto delta = Sub(point, view.origin);
    const auto fAhead = Dot(delta, view.axis.forward);
    if (fAhead <= 0.0f)
        return false;

    fX = -Dot(delta, view.axis.left) / (fAhead * view.fTanHalfX);
    fY = Dot(delta, view.axis.up) / (fAhead * view.fTanHalfY);
    return true;
}

// The box's eight corners on screen, clamped to it; minX, minY, maxX, maxY.
static bool ScreenRect(const AimTarget& target, const View& view, float* pRect)
{
    const auto axis = AnglesToAxis(&Field<float>(target.pEntity, ent::nAngles));
    const auto origin = Origin(target.pEntity);
    pRect[0] = pRect[1] = FLT_MAX;
    pRect[2] = pRect[3] = -FLT_MAX;

    for (int32_t i = 0; i < 8; i++)
    {
        const auto fX = (i & 1) ? target.maxs.x : target.mins.x;
        const auto fY = (i & 2) ? target.maxs.y : target.mins.y;
        const auto fZ = (i & 4) ? target.maxs.z : target.mins.z;
        const auto offset = Add(Add(Scale(axis.forward, fX), Scale(axis.left, fY)), Scale(axis.up, fZ));

        float fScreenX = 0.0f;
        float fScreenY = 0.0f;
        if (!Project(view, Add(origin, offset), fScreenX, fScreenY))
            return false;

        pRect[0] = (std::min)(pRect[0], fScreenX);
        pRect[1] = (std::min)(pRect[1], fScreenY);
        pRect[2] = (std::max)(pRect[2], fScreenX);
        pRect[3] = (std::max)(pRect[3], fScreenY);
    }

    const auto bOnScreen = pRect[0] <= 1.0f && pRect[1] <= 1.0f && pRect[2] >= -1.0f && pRect[3] >= -1.0f;
    for (int32_t i = 0; i < 4; i++)
        pRect[i] = std::clamp(pRect[i], -1.0f, 1.0f);
    return bOnScreen;
}

// Regions are centred on the crosshair; half their size in device coordinates.
static bool InRegion(const float* pRect, float fHalfX, float fHalfY)
{
    return pRect[0] <= fHalfX && pRect[2] >= -fHalfX && pRect[1] <= fHalfY && pRect[3] >= -fHalfY;
}

static bool InVirtualRegion(const float* pRect, float fWidth, float fHeight, float fGrow = 1.0f)
{
    return InRegion(pRect, fWidth / 640.0f * fGrow, fHeight / 480.0f * fGrow);
}

static float CentreArea(const float* pRect)
{
    if (!InRegion(pRect, tune::fCentreX, tune::fCentreY))
        return 0.0f;

    const auto fWidth = (std::min)(pRect[2], tune::fCentreX) - (std::max)(pRect[0], -tune::fCentreX);
    const auto fHeight = (std::min)(pRect[3], tune::fCentreY) - (std::max)(pRect[1], -tune::fCentreY);
    return (std::max)(fWidth, 0.0f) * (std::max)(fHeight, 0.0f);
}

static float CrosshairDistance(const float* pRect)
{
    const auto fX = (std::min)(std::fabs(pRect[0]), std::fabs(pRect[2]));
    const auto fY = (std::min)(std::fabs(pRect[1]), std::fabs(pRect[3]));
    return fX * fX + fY * fY;
}

// AimAssist_AddToTargetList's order: visible first, then most of the centre covered, then nearest the crosshair.
static bool Ahead(const ScreenTarget& a, const ScreenTarget& b)
{
    if (a.target.bVisible != b.target.bVisible)
        return a.target.bVisible;
    if (a.fCentreArea != b.fCentreArea)
        return a.fCentreArea > b.fCentreArea;
    return a.fCrosshairDistance < b.fCrosshairDistance;
}

static void UpdateScreenTargets(const View& view)
{
    aScreenTargets.clear();

    for (const auto& target : aTargets)
    {
        ScreenTarget screen{};
        screen.target = target;
        if (!ScreenRect(target, view, screen.aRect))
            continue;

        screen.fCrosshairDistance = CrosshairDistance(screen.aRect);
        screen.fCentreArea = CentreArea(screen.aRect);
        screen.aimPoint = Add(Origin(target.pEntity), target.aimOffset);
        screen.bSlowdown = InVirtualRegion(screen.aRect, tune::fSlowdownWidth, tune::fSlowdownHeight);
        screen.bAutoAim = InVirtualRegion(screen.aRect, tune::fAutoAimWidth, tune::fAutoAimHeight, 1.0f / view.fZoom);
        screen.bLockon = InVirtualRegion(screen.aRect, tune::fLockonWidth, tune::fLockonHeight);
        screen.bStrafe = InVirtualRegion(screen.aRect, tune::fStrafeWidth, tune::fStrafeHeight);
        aScreenTargets.push_back(screen);
    }

    std::stable_sort(aScreenTargets.begin(), aScreenTargets.end(), Ahead);
}

// The first screen target within the range, which is the only one the 360 looks at.
static const ScreenTarget* FirstInRange(float fRange)
{
    for (const auto& screen : aScreenTargets)
    {
        if (screen.target.fDistanceSq < fRange * fRange)
            return &screen;
    }

    return nullptr;
}

// Steps toward the wanted value at rate per second, landing on it once a step would pass it.
static float Approach(float fCurrent, float fWanted, float fRate, float fDelta)
{
    const auto fDiff = fWanted - fCurrent;
    const auto fStep = fRate * fDelta * fDiff;
    const auto bStep = std::fabs(fDiff) > 0.001f && std::fabs(fStep) <= std::fabs(fDiff);
    return bStep ? fCurrent + fStep : fWanted;
}

static bool HasAmmo()
{
    const auto* pDef = WeaponDef();
    if (!pDef)
        return false;

    const auto nAmmo = Field<int32_t>(game.pPmFlags, ps::nAmmo + Field<int32_t>(pDef, weapon::nAmmoIndex) * 4);
    const auto nClip = Field<int32_t>(game.pPmFlags, ps::nAmmoClip + Field<int32_t>(pDef, weapon::nClipIndex) * 4);
    return nAmmo + nClip != 0;
}

// Mounted weapons always slow down; anything else needs something left to fire.
static bool IsSlowdownActive()
{
    const auto bMounted = (Field<uint32_t>(game.pPmFlags, ps::nWeaponFlags) & ps::nWeaponFlagsMounted) != 0;
    return bMounted || HasAmmo();
}

static float fPitchScale = 1.0f;
static float fYawScale = 1.0f;

static void UpdateSlowdown(float fDelta)
{
    auto fWantPitch = 1.0f;
    auto fWantYaw = 1.0f;

    const auto* pScreen = FirstInRange(WeaponRange(weapon::nSlowdownRange, weapon::nSlowdownRangeAds));
    if (IsSlowdownActive() && pScreen && pScreen->bSlowdown)
    {
        fWantPitch = AdsLerp(tune::fSlowdownPitch, tune::fSlowdownPitchAds);
        fWantYaw = AdsLerp(tune::fSlowdownYaw, tune::fSlowdownYawAds);
    }

    fPitchScale = Approach(fPitchScale, fWantPitch, tune::fSlowdownLerp, fDelta);
    fYawScale = Approach(fYawScale, fWantYaw, tune::fSlowdownLerp, fDelta);

    if (*game.pPmFlags & ps::nFlagOffhand)
        fPitchScale = 1.0f;
}

// Degrees a second that keep the view on something moving across it at this distance.
static float TurnToFollow(const Vec3& velocity, const View& view, float fDistanceSq)
{
    const auto fDistance = std::sqrt(fDistanceSq);
    return fDistance > 0.0f ? Dot(velocity, view.axis.left) / (fDistance * fPi) * 180.0f : 0.0f;
}

// Turns with a target crossing the screen while the player is turning the stick.
static float LockonYaw(const View& view, float fYawAxis)
{
    if (std::fabs(fYawAxis) < tune::fLockonDeflection)
        return 0.0f;

    const auto* pScreen = FirstInRange(WeaponRange(weapon::nLockonRange, weapon::nLockonRangeAds));
    if (!pScreen || !pScreen->bLockon)
        return 0.0f;

    return tune::fLockonStrength * TurnToFollow(pScreen->target.velocity, view, pScreen->target.fDistanceSq);
}

// Cancels the drift the player's own strafing puts on a target.
static float StrafeYaw(const View& view)
{
    const auto* pScreen = FirstInRange(WeaponRange(weapon::nLockonRange, weapon::nLockonRangeAds));
    if (!pScreen || !pScreen->bStrafe)
        return 0.0f;

    const auto velocity = Field<Vec3>(game.pPmFlags, ps::nVelocity);
    return -tune::fStrafeStrength * TurnToFollow(velocity, view, pScreen->target.fDistanceSq);
}

static float AngleNormalize180(float fAngle)
{
    while (fAngle > 180.0f)
        fAngle -= 360.0f;
    while (fAngle < -180.0f)
        fAngle += 360.0f;
    return fAngle;
}

// Like Approach, round the short way.
static float ApproachAngle(float fCurrent, float fWanted, float fRate, float fDelta)
{
    const auto fDiff = AngleNormalize180(fWanted - fCurrent);
    const auto fStep = fRate * fDelta * fDiff;
    return std::fabs(fStep) < std::fabs(fDiff) ? fCurrent + fStep : fCurrent + fDiff;
}

// One snap per press of the sight, onto the first target in reach, eased until it lands.
struct AutoAim
{
    bool bPressHandled = false;
    bool bActive = false;
    Vec3 aimPoint{};
    float fPitch = 0.0f;
    float fYaw = 0.0f;
    float fWantPitch = 0.0f;
    float fWantYaw = 0.0f;
};

static AutoAim autoAim{};

static void AimAt(const View& view)
{
    const auto delta = Sub(autoAim.aimPoint, view.origin);
    autoAim.fWantYaw = std::atan2(delta.y, delta.x) / fDegToRad;
    autoAim.fWantPitch = -std::atan2(delta.z, std::hypot(delta.x, delta.y)) / fDegToRad;
}

static bool IsWeaponBusy()
{
    const auto nState = Field<int32_t>(game.pPmFlags, ps::nWeaponState);
    return std::ranges::find(aBusyWeaponStates, nState) != std::end(aBusyWeaponStates);
}

static void StartAutoAim(const View& view)
{
    autoAim.bPressHandled = true;
    if (IsWeaponBusy())
        return;

    const auto it = std::ranges::find_if(aScreenTargets, [](const auto& s) { return s.target.bCanAutoAim; });
    if (it == aScreenTargets.end() || !it->bAutoAim || it->target.bOnCrosshair)
        return;

    const auto* pAngles = &Field<float>(game.pViewOrigin, refdef::nViewAngles);
    autoAim.bActive = true;
    autoAim.aimPoint = it->aimPoint;
    autoAim.fPitch = pAngles[0];
    autoAim.fYaw = pAngles[1];
    AimAt(view);
}

// Pitch and yaw to add this frame.
static std::pair<float, float> UpdateAutoAim(const View& view, bool bAdsHeld, float fDelta)
{
    if (!bAdsHeld)
    {
        autoAim = {};
        return {};
    }

    if (!autoAim.bPressHandled)
        StartAutoAim(view);
    if (!autoAim.bActive)
        return {};

    if (AdsFraction() < 1.0f)
        AimAt(view);

    const auto fPitch = ApproachAngle(autoAim.fPitch, autoAim.fWantPitch, tune::fAutoAimLerp, fDelta);
    const auto fYaw = ApproachAngle(autoAim.fYaw, autoAim.fWantYaw, tune::fAutoAimLerp, fDelta);
    const auto fPitchStep = AngleNormalize180(fPitch - autoAim.fPitch);
    const auto fYawStep = AngleNormalize180(fYaw - autoAim.fYaw);
    autoAim.fPitch = fPitch;
    autoAim.fYaw = fYaw;

    if (std::fabs(fPitchStep) < tune::fAutoAimDone && std::fabs(fYawStep) <= tune::fAutoAimDone)
        autoAim.bActive = false;

    return { fPitchStep, fYawStep };
}

static float fYawRate = 0.0f;

// The fast rate builds up and dies down at a fixed pace, and waits while auto aim moves the view.
static void UpdateYawRate(const AimInput& input)
{
    const auto fSlow = AdsLerp(tune::fTurnYaw, tune::fTurnYawAds) * input.fSensitivity;
    const auto fFast = AdsLerp(tune::fRampYaw, tune::fRampYawAds) * input.fSensitivity;
    if (autoAim.bActive)
    {
        fYawRate = fSlow;
        return;
    }

    const auto fPast = std::fabs(input.fYawAxis) - tune::fRampYawMin;
    const auto fRamp = std::clamp(fPast / (tune::fRampYawMax - tune::fRampYawMin), 0.0f, 1.0f);
    const auto fDiff = fSlow + (fFast - fSlow) * fRamp - fYawRate;
    fYawRate += std::clamp(fDiff, -tune::fRampYawDown * input.fDelta, tune::fRampYawUp * input.fDelta);
}

// The stick's own turn. Zoom slows it with the view, which is what keeps binoculars and scopes steady.
static AimResult StickTurn(const AimInput& input, float fZoom)
{
    UpdateYawRate(input);

    // aim_scale_view_axis: the weaker axis loses as much as the stronger one leads by.
    const auto fLead = std::fabs(input.fPitchAxis) - std::fabs(input.fYawAxis);
    const auto fPitchAxis = input.fPitchAxis * (1.0f - (std::max)(-fLead, 0.0f));
    const auto fYawAxis = input.fYawAxis * (1.0f - (std::max)(fLead, 0.0f));

    const auto fPitchRate = AdsLerp(tune::fTurnPitch, tune::fTurnPitchAds) * input.fSensitivity;
    const auto fStep = fZoom * input.fDelta;
    return { fPitchAxis * fPitchRate * fPitchScale * fStep, fYawAxis * fYawRate * fYawScale * fStep };
}

static bool bEnabled = true;
static bool bFound = false;

static void Reset()
{
    fPitchScale = fYawScale = 1.0f;
    autoAim = {};
    aScreenTargets.clear();
}

static AimResult AssistTurn(const AimInput& input, const View& view)
{
    fClock += input.fDelta;
    UpdateTargets(view, input.fDelta);
    UpdateScreenTargets(view);

    const auto [fAutoPitch, fAutoYaw] = UpdateAutoAim(view, input.bAdsHeld, input.fDelta);
    UpdateSlowdown(input.fDelta);
    return { fAutoPitch, fAutoYaw + (LockonYaw(view, input.fYawAxis) + StrafeYaw(view)) * input.fDelta };
}

// Called on the main thread from the usercmd, with the pad in charge.
export AimResult AimFrame(const AimInput& input)
{
    if (input.fDelta <= 0.0f)
        return {};

    if (!bFound)
        return StickTurn(input, 1.0f);

    AimResult assist{};
    const auto view = ReadView();
    if (bEnabled && *game.ppEntities && WeaponDef())
        assist = AssistTurn(input, view);
    else
        Reset();

    const auto turn = StickTurn(input, view.fZoom);
    return { assist.fPitch + turn.fPitch, assist.fYaw + turn.fYaw };
}

static bool FindEngine()
{
    auto viewFov = hook::pattern(szViewFovPattern);
    auto calcFov = hook::pattern(szCalcFovPattern);
    auto sightTrace = hook::pattern(szSightTracePattern);
    auto entities = hook::pattern(szEntitiesPattern);
    if (viewFov.empty() || calcFov.empty() || sightTrace.empty() || entities.empty())
        return false;

    game.pPmFlags = *viewFov.get_first<uint32_t*>(nPmFlagsOperand);
    game.pOffhand = *viewFov.get_first<int32_t*>(nOffhandOperand);
    game.pWeapon = *viewFov.get_first<int32_t*>(nWeaponOperand);
    game.ppWeaponDefs = *viewFov.get_first<uint8_t**>(nWeaponDefsOperand);
    game.pViewOrigin = *calcFov.get_first<float*>(nViewOriginOperand);
    game.ppEntities = *entities.get_first<uint8_t**>(2);
    game.pSightTrace = sightTrace.get_first();
    return true;
}

class AimAssistSetting
{
public:
    AimAssistSetting()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindBool(bEnabled, PREF_AIMASSIST);
            bFound = FindEngine();
            if (!bFound)
                LogWarn("AimAssist: engine code not found, no aim assist");
        };
    }
} AimAssistSetting;
