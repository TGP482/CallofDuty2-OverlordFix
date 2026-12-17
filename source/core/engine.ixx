module;

#include <common.hxx>
#include <d3d9.h>

export module engine;

import common;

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
        const char* szValue;
    };                   // 0x08
};

static_assert(offsetof(Dvar, bModified) == 0x07);
static_assert(offsetof(Dvar, nValue) == 0x08);

// vidConfig as R_BeginRegistration copies it out to the exe.
export struct VidConfig
{
    int32_t nWidth;         // 0x00
    int32_t nHeight;        // 0x04
    int32_t nRefreshRate;   // 0x08
    int32_t bFullscreen;    // 0x0C
    float fAspect;          // 0x10
    float fPixelAspect;     // 0x14
};

static_assert(offsetof(VidConfig, fAspect) == 0x10);

// One entry of the renderer's target table; the frame buffer is the first.
export struct RenderTarget
{
    void* pImage;                       // 0x00
    IDirect3DSurface9* pColor;          // 0x04
    IDirect3DSurface9* pDepthStencil;   // 0x08
    int32_t nWidth;                     // 0x0C
    int32_t nHeight;                    // 0x10
};

static_assert(offsetof(RenderTarget, nWidth) == 0x0C);

// R_InitRenderTargets from its start: the frame buffer target, its address in EAX, is set up first.
// Stops short of +17, where Internal Resolution hooks, so later lookups still match.
export constexpr auto szInitRenderTargetsPattern = "83 EC 24 53 55 56 57 B8 ? ? ? ? E8 ? ? ? ?";
export constexpr ptrdiff_t nFrameBufferOperand = 8;

// R_InitGraphicsApi just past R_SetVidConfig, ahead of the copy into the exe's mirror of the size.
static constexpr auto szVidConfigPattern = "8B C7 E8 ? ? ? ? 8B 15 ? ? ? ? A1 ? ? ? ? 89 15";
static constexpr ptrdiff_t nVidConfigHook = 7;
static constexpr ptrdiff_t nVidConfigOperand = 9;

static VidConfig* pVidConfig = nullptr;

export VidConfig* RendererVidConfig()
{
    return pVidConfig;
}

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

// Cbuf_AddText, text in EAX.
static constexpr auto szAddTextPattern = "53 56 57 8B F0 8D 50 01 8A 08 40 84 C9 75 F9 2B C2 8B 15 ? ? ? ? 8B 5A 08 8B 7A 04";
static void* pAddText = nullptr;

export bool CanAddCommand()
{
    return pAddText != nullptr;
}

// Not thread safe: main thread only. The text ends in a newline.
export void AddCommand(const char* szText)
{
    auto* pFunction = pAddText;
    __asm
    {
        mov eax, szText
        call pFunction
    }
}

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

// config.cfg creates dvars as strings until the engine registers them with their real type.
static constexpr uint8_t nStringType = 7;

// Null before the renderer has loaded, or for a name not registered yet.
export Dvar* FindDvar(const char* szName)
{
    auto* pDvar = FindVar ? FindVar(szName) : nullptr;
    return pDvar && pDvar->nType != nStringType ? pDvar : nullptr;
}

// Dvar_SetFromStringByName from its start. It makes a string dvar for a name that has none yet.
static constexpr auto szSetFromStringPattern =
    "56 8B 74 24 08 56 E8 ? ? ? ? 83 C4 04 85 C0 75 15 8B 44 24 0C 68 00 40 00 00 50 56 E8";

using SetFromString_t = void(__cdecl*)(const char* szName, const char* szText);
static SetFromString_t SetFromString = nullptr;

// Main thread only. Null when the engine call was not found.
export Dvar* SetDvarText(const char* szName, const char* szText)
{
    if (!SetFromString || !FindVar)
        return nullptr;

    SetFromString(szName, szText);
    return FindVar(szName);
}

// The set command's function, name in EDI and text in EBX.
static constexpr auto szSetCommandPattern =
    "56 57 E8 ? ? ? ? 8B F0 83 C4 04 85 F6 75 13 68 00 40 00 00 53 57 E8";
static void* pSetCommand = nullptr;

// Main thread only. As typed in the console, so a setting that needs vid_restart waits for it.
export void SetDvarAsPlayer(const char* szName, const char* szText)
{
    auto* pFunction = pSetCommand;
    if (!pFunction)
        return;

    __asm
    {
        mov eax, pFunction
        mov edi, szName
        mov ebx, szText
        call eax
    }
}

// The text of a string dvar, else empty. config.cfg and the first boot leave every dvar as one until it is registered.
export std::string StringDvarText(const char* szName)
{
    const auto* pDvar = FindVar ? FindVar(szName) : nullptr;
    return pDvar && pDvar->nType == nStringType ? pDvar->szValue : "";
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

    OverlordFix::onIniFileChange() += [szName, fn]()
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

// The table entries are the exe's own functions, so hooking them covers the exe's registrations too.
static void HookDvarFunctions(uint8_t* pImport)
{
    const auto Entry = [pImport](ptrdiff_t nOffset) { return *reinterpret_cast<void**>(pImport + nOffset); };

    FindVar = reinterpret_cast<FindVar_t>(Entry(RefImport::nFindVar));
    RegisterBoolHook = safetyhook::create_inline(Entry(RefImport::nRegisterBool), RegisterBool_Hook);
    RegisterIntHook = safetyhook::create_inline(Entry(RefImport::nRegisterInt), RegisterInt_Hook);
    RegisterFloatHook = safetyhook::create_inline(Entry(RefImport::nRegisterFloat), RegisterFloat_Hook);
    RegisterEnumHook = safetyhook::create_inline(Entry(RefImport::nRegisterEnum), RegisterEnum_Hook);
}

// Leaked on purpose: the renderer can be unloaded, and a destructor would restore bytes into freed memory.
static SafetyHookInline* pGetRefAPIHook = nullptr;

static void* __cdecl GetRefAPI_Hook(int32_t nVersion, uint8_t* pImport)
{
    if (nVersion == RefImport::nVersion && !FindVar)
        HookDvarFunctions(pImport);

    auto* pExport = pGetRefAPIHook->ccall<void*>(nVersion, pImport);

    for (const auto& watch : Watches())
    {
        if (auto* pDvar = FindDvar(watch.name.c_str()))
            watch.fn(pDvar);
    }

    OverlordFix::onRendererLoadEvent().executeAll();
    return pExport;
}

static void HookVidConfig()
{
    auto pattern = hook::module_pattern(hRenderer, szVidConfigPattern);
    if (pattern.empty())
        return;

    pVidConfig = *pattern.get_first<VidConfig*>(nVidConfigOperand);
    new SafetyHookMid(safetyhook::create_mid(pattern.get_first(nVidConfigHook), [](SafetyHookContext&)
    {
        OverlordFix::onVidConfigEvent().executeAll();
    }));
}

static void HookRenderer()
{
    hRenderer = GetModuleHandleW(L"gfx_d3d_x86_s.dll");
    auto* pGetRefAPI = hRenderer ? GetProcAddress(hRenderer, "GetRefAPI") : nullptr;

    if (!pGetRefAPI)
        return;

    pGetRefAPIHook = new SafetyHookInline(safetyhook::create_inline(pGetRefAPI, GetRefAPI_Hook));
    HookVidConfig();
}

class Engine
{
public:
    Engine()
    {
        OverlordFix::onInitEvent() += []()
        {
            auto addText = hook::pattern(szAddTextPattern);
            if (!addText.empty())
                pAddText = addText.get_first();

            auto setFromString = hook::pattern(szSetFromStringPattern);
            if (!setFromString.empty())
                SetFromString = reinterpret_cast<SetFromString_t>(setFromString.get_first());

            auto setCommand = hook::pattern(szSetCommandPattern);
            if (!setCommand.empty())
                pSetCommand = setCommand.get_first();

            CallbackHandler::RegisterCallback(L"gfx_d3d_x86_s.dll", HookRenderer);
        };
    }
} Engine;
