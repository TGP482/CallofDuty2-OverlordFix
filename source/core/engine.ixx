module;

#include <common.hxx>

export module engine;

import common;
import logging;

// Console variable as the engine lays it out; current value at 0x08.
export struct Dvar
{
    const char* szName;  // 0x00
    uint16_t nFlags;     // 0x04
    uint8_t nType;       // 0x06
    bool bModified;      // 0x07
    union
    {
        bool bValue;
        int32_t nValue;
        float fValue;
    };                   // 0x08
};

static_assert(offsetof(Dvar, bModified) == 0x07);
static_assert(offsetof(Dvar, nValue) == 0x08);

// The renderer's import table, filled by the exe and handed to GetRefAPI; byte offsets of the dvar calls.
struct RefImport
{
    static constexpr int32_t nVersion = 0x3C;
    static constexpr ptrdiff_t nFindVar = 0x64;
    static constexpr ptrdiff_t nRegisterBool = 0x68;
    static constexpr ptrdiff_t nRegisterInt = 0x6C;
    static constexpr ptrdiff_t nRegisterFloat = 0x70;
    static constexpr ptrdiff_t nRegisterEnum = 0x78;
};

using FindVar_t = Dvar*(__cdecl*)(const char* szName);
using GetRefAPI_t = void*(__cdecl*)(int32_t nVersion, uint8_t* pImport);

static FindVar_t FindVar = nullptr;

static SafetyHookInline RegisterBoolHook{};
static SafetyHookInline RegisterIntHook{};
static SafetyHookInline RegisterFloatHook{};
static SafetyHookInline RegisterEnumHook{};

export HMODULE hRenderer = nullptr;

struct DvarWatch
{
    std::string name;
    std::function<void(Dvar*)> fn;
};

struct EnumDefault
{
    std::string name;
    std::function<int32_t(const char** ppNames, int32_t nDefault)> fn;
};

struct FloatRange
{
    std::string name;
    float fMin;
    float fMax;
};

static std::vector<DvarWatch>& Watches()
{
    static std::vector<DvarWatch> watches;
    return watches;
}

static std::vector<EnumDefault>& EnumDefaults()
{
    static std::vector<EnumDefault> defaults;
    return defaults;
}

static std::vector<FloatRange>& FloatRanges()
{
    static std::vector<FloatRange> ranges;
    return ranges;
}

static bool SameName(const std::string& name, const char* szName)
{
    return szName && _stricmp(name.c_str(), szName) == 0;
}

static void NotifyRegistered(const char* szName, Dvar* pDvar)
{
    if (!pDvar)
        return;

    for (const auto& watch : Watches())
    {
        if (SameName(watch.name, szName))
            watch.fn(pDvar);
    }
}

static Dvar* __cdecl RegisterBool_Hook(const char* szName, int32_t nValue, int32_t nFlags)
{
    auto* pDvar = RegisterBoolHook.ccall<Dvar*>(szName, nValue, nFlags);
    NotifyRegistered(szName, pDvar);
    return pDvar;
}

static Dvar* __cdecl RegisterInt_Hook(const char* szName, int32_t nValue, int32_t nMin, int32_t nMax, int32_t nFlags)
{
    auto* pDvar = RegisterIntHook.ccall<Dvar*>(szName, nValue, nMin, nMax, nFlags);
    NotifyRegistered(szName, pDvar);
    return pDvar;
}

static Dvar* __cdecl RegisterFloat_Hook(const char* szName, float fValue, float fMin, float fMax, int32_t nFlags)
{
    for (const auto& range : FloatRanges())
    {
        if (!SameName(range.name, szName))
            continue;

        fMin = range.fMin;
        fMax = range.fMax;
    }

    auto* pDvar = RegisterFloatHook.ccall<Dvar*>(szName, fValue, fMin, fMax, nFlags);
    NotifyRegistered(szName, pDvar);
    return pDvar;
}

static Dvar* __cdecl RegisterEnum_Hook(const char* szName, const char** ppNames, int32_t nDefault, int32_t nFlags)
{
    for (const auto& enumDefault : EnumDefaults())
    {
        if (SameName(enumDefault.name, szName))
            nDefault = enumDefault.fn(ppNames, nDefault);
    }

    auto* pDvar = RegisterEnumHook.ccall<Dvar*>(szName, ppNames, nDefault, nFlags);
    NotifyRegistered(szName, pDvar);
    return pDvar;
}

// Null before the renderer has loaded, or for a name the engine does not know.
export Dvar* FindDvar(const char* szName)
{
    return FindVar ? FindVar(szName) : nullptr;
}

// Runs fn now if the dvar exists, and again whenever the engine registers it.
export void WatchDvar(std::string name, std::function<void(Dvar*)> fn)
{
    if (auto* pDvar = FindDvar(name.c_str()))
        fn(pDvar);

    Watches().push_back({ std::move(name), std::move(fn) });
}

// Applies a setting to the dvar whenever it registers and on every ini re-read.
export void ApplyToDvar(const char* szName, void (*fn)(Dvar*))
{
    WatchDvar(szName, fn);

    COD2Fix::onIniFileChange() += [szName, fn]()
    {
        if (auto* pDvar = FindDvar(szName))
            fn(pDvar);
    };
}

// Picks the default of an enum dvar from its value names; a value from config.cfg still wins.
export void SetEnumDefault(std::string name, std::function<int32_t(const char** ppNames, int32_t nDefault)> fn)
{
    EnumDefaults().push_back({ std::move(name), std::move(fn) });
}

// Replaces the range a float dvar is registered with, so the console and config.cfg can set it.
export void SetFloatRange(std::string name, float fMin, float fMax)
{
    FloatRanges().push_back({ std::move(name), fMin, fMax });
}

// The table entries are the exe's own functions, so hooking them covers the exe's registrations too.
static void HookDvarFunctions(uint8_t* pImport)
{
    const auto Entry = [pImport](ptrdiff_t nOffset) { return *reinterpret_cast<void**>(pImport + nOffset); };

    FindVar = reinterpret_cast<FindVar_t>(Entry(RefImport::nFindVar));
    RegisterBoolHook = safetyhook::create_inline(Entry(RefImport::nRegisterBool), RegisterBool_Hook);
    RegisterIntHook = safetyhook::create_inline(Entry(RefImport::nRegisterInt), RegisterInt_Hook);
    RegisterFloatHook = safetyhook::create_inline(Entry(RefImport::nRegisterFloat), RegisterFloat_Hook);
    RegisterEnumHook = safetyhook::create_inline(Entry(RefImport::nRegisterEnum), RegisterEnum_Hook);

    LogInfo("Engine: FindVar {} bool {} int {} float {} enum {}", Entry(RefImport::nFindVar),
        RegisterBoolHook.enabled(), RegisterIntHook.enabled(), RegisterFloatHook.enabled(),
        RegisterEnumHook.enabled());
}

// Leaked on purpose: the renderer can be unloaded, and a destructor would restore bytes into freed memory.
static SafetyHookInline* pGetRefAPIHook = nullptr;

static void* __cdecl GetRefAPI_Hook(int32_t nVersion, uint8_t* pImport)
{
    if (nVersion != RefImport::nVersion)
        LogWarn("Engine: GetRefAPI version {:X}, expected {:X}", nVersion, RefImport::nVersion);
    else if (!FindVar)
        HookDvarFunctions(pImport);

    auto* pExport = pGetRefAPIHook->ccall<void*>(nVersion, pImport);

    for (const auto& watch : Watches())
    {
        if (auto* pDvar = FindDvar(watch.name.c_str()))
            watch.fn(pDvar);
    }

    COD2Fix::onRendererLoadEvent().executeAll();
    return pExport;
}

static void HookRenderer()
{
    hRenderer = GetModuleHandleW(L"gfx_d3d_x86_s.dll");
    auto* pGetRefAPI = hRenderer ? GetProcAddress(hRenderer, "GetRefAPI") : nullptr;

    if (pGetRefAPI)
        pGetRefAPIHook = new SafetyHookInline(safetyhook::create_inline(pGetRefAPI, GetRefAPI_Hook));

    LogInfo("Engine: renderer at {} GetRefAPI hook {}", static_cast<void*>(hRenderer),
        pGetRefAPIHook && pGetRefAPIHook->enabled());
}

class Engine
{
public:
    Engine()
    {
        COD2Fix::onInitEvent() += []()
        {
            CallbackHandler::RegisterCallback(L"gfx_d3d_x86_s.dll", HookRenderer);
        };
    }
} Engine;
