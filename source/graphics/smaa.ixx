/* SMAA over the finished frame, HUD included: edges from luma, blend weights from the reference area and
   search lookups, then the frame blended. Ahead of Console Gamma, which grades the anti aliased frame. */

module;

#include <common.hxx>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <Textures/AreaTex.h>
#include <Textures/SearchTex.h>

export module smaa;

import common;
import device;
import settings;

template<typename T>
static void SafeRelease(T*& ptr)
{
    if (ptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

static std::atomic<bool> bSmaa = false;

// Set when the internal resolution pass has already run it on its own frame.
static bool bAppliedThisFrame = false;

// Ultra's threshold and corner rounding with High's search steps.
static constexpr const char* szConfig = R"(
#define SMAA_THRESHOLD 0.05
#define SMAA_MAX_SEARCH_STEPS 16
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#define SMAA_CORNER_ROUNDING 25
float4 SmaaMetrics : register(c0);
float4 SmaaHalfPixel : register(c1);
#define SMAA_HLSL_3
#define SMAA_RT_METRICS SmaaMetrics
)";

// After the reference shader: one vertex and one pixel entry per pass.
static constexpr const char* szPasses = R"(
sampler2D Tex0 : register(s0);
sampler2D Tex1 : register(s1);
sampler2D Tex2 : register(s2);

float4 ClipPosition(float2 uv)
{
    return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0) + SmaaHalfPixel.xy, 0.0, 1.0);
}

void EdgesVS(float2 corner : POSITION, out float4 pos : POSITION, out float2 uv : TEXCOORD0,
             out float4 offset[3] : TEXCOORD1)
{
    uv = corner;
    pos = ClipPosition(uv);
    SMAAEdgeDetectionVS(uv, offset);
}

void WeightsVS(float2 corner : POSITION, out float4 pos : POSITION, out float2 uv : TEXCOORD0,
               out float2 pixel : TEXCOORD1, out float4 offset[3] : TEXCOORD2)
{
    uv = corner;
    pos = ClipPosition(uv);
    SMAABlendingWeightCalculationVS(uv, pixel, offset);
}

void BlendVS(float2 corner : POSITION, out float4 pos : POSITION, out float2 uv : TEXCOORD0,
             out float4 offset : TEXCOORD1)
{
    uv = corner;
    pos = ClipPosition(uv);
    SMAANeighborhoodBlendingVS(uv, offset);
}

float4 EdgesPS(float2 uv : TEXCOORD0, float4 offset[3] : TEXCOORD1) : COLOR0
{
    return float4(SMAALumaEdgeDetectionPS(uv, offset, Tex0), 0.0, 0.0);
}

float4 WeightsPS(float2 uv : TEXCOORD0, float2 pixel : TEXCOORD1, float4 offset[3] : TEXCOORD2) : COLOR0
{
    return SMAABlendingWeightCalculationPS(uv, pixel, offset, Tex0, Tex1, Tex2, float4(0.0, 0.0, 0.0, 0.0));
}

float4 BlendPS(float2 uv : TEXCOORD0, float4 offset : TEXCOORD1) : COLOR0
{
    return SMAANeighborhoodBlendingPS(uv, offset, Tex0, Tex1);
}
)";

enum Pass : uint32_t
{
    PASS_EDGES,
    PASS_WEIGHTS,
    PASS_BLEND,
    PASS_COUNT,
};

static constexpr const char* VertexEntries[PASS_COUNT] = { "EdgesVS", "WeightsVS", "BlendVS" };
static constexpr const char* PixelEntries[PASS_COUNT] = { "EdgesPS", "WeightsPS", "BlendPS" };

struct Lookup
{
    UINT nWidth;
    UINT nHeight;
    UINT nPitch;
    const unsigned char* pBytes;
};

static const Lookup AreaLookup{ AREATEX_WIDTH, AREATEX_HEIGHT, AREATEX_PITCH, areaTexBytes };
static const Lookup SearchLookup{ SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, SEARCHTEX_PITCH, searchTexBytes };

// The reference SMAA.hlsl, built in from external/smaa by Versioninfo.rc.
static const std::string& ShaderSource()
{
    static const auto source = []() -> std::string
    {
        HMODULE hModule = nullptr;
        const auto nFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        GetModuleHandleExW(nFlags, reinterpret_cast<LPCWSTR>(&bSmaa), &hModule);

        auto hInfo = FindResourceW(hModule, L"SMAA_HLSL", RT_RCDATA);
        auto hData = hInfo ? LoadResource(hModule, hInfo) : nullptr;
        auto* pText = hData ? static_cast<const char*>(LockResource(hData)) : nullptr;
        if (!pText)
            return {};

        return std::string(szConfig) + std::string(pText, SizeofResource(hModule, hInfo)) + szPasses;
    }();
    return source;
}

// System d3dcompiler, as Console Gamma.
static pD3DCompile Compiler()
{
    static auto pCompile = []() -> pD3DCompile
    {
        auto hModule = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!hModule)
            hModule = LoadLibraryW(L"d3dcompiler_43.dll");
        return hModule ? reinterpret_cast<pD3DCompile>(GetProcAddress(hModule, "D3DCompile")) : nullptr;
    }();
    return pCompile;
}

static bool Compile(const char* szEntry, const char* szProfile, std::vector<uint8_t>& vCode)
{
    auto pCompile = Compiler();
    const auto& source = ShaderSource();
    if (!pCompile || source.empty())
        return false;

    ID3DBlob* pCode = nullptr;
    ID3DBlob* pErrors = nullptr;
    const auto hr = pCompile(source.data(), source.size(), "smaa", nullptr, nullptr, szEntry, szProfile,
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCode, &pErrors);

    if (SUCCEEDED(hr) && pCode)
    {
        const auto* pStart = static_cast<const uint8_t*>(pCode->GetBufferPointer());
        vCode.assign(pStart, pStart + pCode->GetBufferSize());
    }

    SafeRelease(pErrors);
    SafeRelease(pCode);
    return !vCode.empty();
}

struct Target
{
    IDirect3DTexture9* pTex = nullptr;
    IDirect3DSurface9* pSurf = nullptr;
    D3DSURFACE_DESC Desc{};

    void Release()
    {
        SafeRelease(pSurf);
        SafeRelease(pTex);
        Desc = {};
    }

    bool Ensure(IDirect3DDevice9* pDevice, const D3DSURFACE_DESC& size, D3DFORMAT eFormat)
    {
        if (pSurf && Desc.Width == size.Width && Desc.Height == size.Height && Desc.Format == eFormat)
            return true;

        Release();
        if (FAILED(pDevice->CreateTexture(size.Width, size.Height, 1, D3DUSAGE_RENDERTARGET, eFormat,
                                          D3DPOOL_DEFAULT, &pTex, nullptr))
            || FAILED(pTex->GetSurfaceLevel(0, &pSurf)))
        {
            Release();
            return false;
        }

        pSurf->GetDesc(&Desc);
        return true;
    }
};

struct Input
{
    IDirect3DTexture9* pTexture;
    D3DTEXTUREFILTERTYPE eFilter;
};

static IDirect3DDevice9* pOwner = nullptr;
static IDirect3DVertexShader9* pVertexShaders[PASS_COUNT]{};
static IDirect3DPixelShader9* pPixelShaders[PASS_COUNT]{};
static IDirect3DTexture9* pArea = nullptr;
static IDirect3DTexture9* pSearch = nullptr;
static Target Frame;
static Target Edges;
static Target Weights;
static IDirect3DStateBlock9* pStateBlock = nullptr;
static bool bSetupFailed = false;

// Default pool, so gone before every Reset.
static void ReleaseTargets()
{
    Frame.Release();
    Edges.Release();
    Weights.Release();
    SafeRelease(pStateBlock);
}

static void ReleaseAll()
{
    ReleaseTargets();
    SafeRelease(pSearch);
    SafeRelease(pArea);
    for (auto*& pShader : pPixelShaders)
        SafeRelease(pShader);
    for (auto*& pShader : pVertexShaders)
        SafeRelease(pShader);
}

// Area is two channels, so A8L8 with SMAA_HLSL_3 reading it as .ra; search is L8.
static bool CreateLookup(IDirect3DDevice9* pDevice, const Lookup& lookup, D3DFORMAT eFormat, IDirect3DTexture9*& pOut)
{
    if (FAILED(pDevice->CreateTexture(lookup.nWidth, lookup.nHeight, 1, 0, eFormat, D3DPOOL_MANAGED, &pOut, nullptr)))
        return false;

    D3DLOCKED_RECT rect{};
    if (FAILED(pOut->LockRect(0, &rect, nullptr, 0)))
    {
        SafeRelease(pOut);
        return false;
    }

    auto* pRows = static_cast<uint8_t*>(rect.pBits);
    for (UINT y = 0; y < lookup.nHeight; y++)
        std::memcpy(pRows + y * rect.Pitch, lookup.pBytes + y * lookup.nPitch, lookup.nPitch);

    pOut->UnlockRect(0);
    return true;
}

static bool CreateShaders(IDirect3DDevice9* pDevice)
{
    for (uint32_t i = 0; i < PASS_COUNT; i++)
    {
        std::vector<uint8_t> vVertex;
        std::vector<uint8_t> vPixel;
        if (!Compile(VertexEntries[i], "vs_3_0", vVertex) || !Compile(PixelEntries[i], "ps_3_0", vPixel)
            || FAILED(pDevice->CreateVertexShader(reinterpret_cast<const DWORD*>(vVertex.data()), &pVertexShaders[i]))
            || FAILED(pDevice->CreatePixelShader(reinterpret_cast<const DWORD*>(vPixel.data()), &pPixelShaders[i])))
            return false;
    }
    return true;
}

static bool EnsureSetup(IDirect3DDevice9* pDevice)
{
    if (pDevice != pOwner)
    {
        ReleaseAll();
        pOwner = pDevice;
        bSetupFailed = false;
    }

    if (pSearch || bSetupFailed)
        return pSearch != nullptr;

    bSetupFailed = !CreateShaders(pDevice)
        || !CreateLookup(pDevice, AreaLookup, D3DFMT_A8L8, pArea)
        || !CreateLookup(pDevice, SearchLookup, D3DFMT_L8, pSearch);
    return !bSetupFailed;
}

static void SetPassState(IDirect3DDevice9* pDevice)
{
    pDevice->SetDepthStencilSurface(nullptr);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000F);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    for (DWORD i = 0; i < 3; i++)
    {
        pDevice->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        pDevice->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        pDevice->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        pDevice->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE);
    }

    pDevice->SetFVF(D3DFVF_XYZ);
}

static void Draw(IDirect3DDevice9* pDevice, Pass ePass, IDirect3DSurface9* pTarget,
                 std::initializer_list<Input> inputs)
{
    pDevice->SetRenderTarget(0, pTarget);

    DWORD nStage = 0;
    for (const auto& input : inputs)
    {
        pDevice->SetTexture(nStage, input.pTexture);
        pDevice->SetSamplerState(nStage, D3DSAMP_MINFILTER, input.eFilter);
        pDevice->SetSamplerState(nStage, D3DSAMP_MAGFILTER, input.eFilter);
        nStage++;
    }

    pDevice->SetVertexShader(pVertexShaders[ePass]);
    pDevice->SetPixelShader(pPixelShaders[ePass]);

    const float fTriangle[3][3] = { { 0.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 0.0f, 2.0f, 0.0f } };
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, fTriangle, sizeof(fTriangle[0]));
}

static void DrawPasses(IDirect3DDevice9* pDevice, IDirect3DSurface9* pTarget, const D3DSURFACE_DESC& desc)
{
    const float fWidth = static_cast<float>(desc.Width);
    const float fHeight = static_cast<float>(desc.Height);

    // D3D9 samples texel corners; half a pixel moves the triangle onto centres.
    const float fConstants[2][4] =
    {
        { 1.0f / fWidth, 1.0f / fHeight, fWidth, fHeight },
        { -1.0f / fWidth, 1.0f / fHeight, 0.0f, 0.0f },
    };
    pDevice->SetVertexShaderConstantF(0, &fConstants[0][0], 2);
    pDevice->SetPixelShaderConstantF(0, &fConstants[0][0], 2);

    // Edge detection discards where there is no edge, so the edges start clear.
    pDevice->SetRenderTarget(0, Edges.pSurf);
    pDevice->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);

    Draw(pDevice, PASS_EDGES, Edges.pSurf, { { Frame.pTex, D3DTEXF_POINT } });
    Draw(pDevice, PASS_WEIGHTS, Weights.pSurf,
         { { Edges.pTex, D3DTEXF_LINEAR }, { pArea, D3DTEXF_LINEAR }, { pSearch, D3DTEXF_POINT } });
    Draw(pDevice, PASS_BLEND, pTarget, { { Frame.pTex, D3DTEXF_LINEAR }, { Weights.pTex, D3DTEXF_LINEAR } });

    for (DWORD i = 0; i < 3; i++)
        pDevice->SetTexture(i, nullptr);
}

// Anti aliases a render target in place.
static void Antialias(IDirect3DDevice9* pDevice, IDirect3DSurface9* pTarget)
{
    if (!EnsureSetup(pDevice))
        return;

    D3DSURFACE_DESC desc{};
    pTarget->GetDesc(&desc);

    const bool bReady = Frame.Ensure(pDevice, desc, desc.Format)
        && Edges.Ensure(pDevice, desc, D3DFMT_A8R8G8B8)
        && Weights.Ensure(pDevice, desc, D3DFMT_A8R8G8B8)
        && (pStateBlock || SUCCEEDED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)))
        && SUCCEEDED(pDevice->StretchRect(pTarget, nullptr, Frame.pSurf, nullptr, D3DTEXF_NONE));

    if (!bReady)
        return;

    pStateBlock->Capture();

    // A state block does not cover render targets.
    IDirect3DSurface9* pOldTarget = nullptr;
    IDirect3DSurface9* pOldDepth = nullptr;
    pDevice->GetRenderTarget(0, &pOldTarget);
    pDevice->GetDepthStencilSurface(&pOldDepth);

    const bool bOpenedScene = SUCCEEDED(pDevice->BeginScene());
    SetPassState(pDevice);
    DrawPasses(pDevice, pTarget, desc);
    if (bOpenedScene)
        pDevice->EndScene();

    // Before the state block: SetRenderTarget resets the viewport the block puts back.
    if (pOldTarget)
    {
        pDevice->SetRenderTarget(0, pOldTarget);
        pDevice->SetDepthStencilSurface(pOldDepth);
    }

    pStateBlock->Apply();

    SafeRelease(pOldDepth);
    SafeRelease(pOldTarget);
}

// The internal resolution pass hands its frame over before scaling it, so edges are found at the size
// they were drawn at.
export void ApplySmaa(IDirect3DDevice9* pDevice, IDirect3DSurface9* pTarget)
{
    if (!bSmaa)
        return;

    bAppliedThisFrame = true;
    Antialias(pDevice, pTarget);
}

static void ApplyToBackBuffer(IDirect3DDevice9* pDevice)
{
    IDirect3DSurface9* pBackBuffer = nullptr;
    if (FAILED(pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pBackBuffer)) || !pBackBuffer)
        return;

    Antialias(pDevice, pBackBuffer);
    SafeRelease(pBackBuffer);
}

// After the internal resolution pass at 10, ahead of Console Gamma's 50.
static constexpr int nSmaaPriority = 40;

class Smaa
{
public:
    Smaa()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindBool(bSmaa, PREF_SMAA);
        };

        OverlordFix::onPresentEvent().add([]()
        {
            auto* pDevice = GameDevice();
            if (!std::exchange(bAppliedThisFrame, false) && pDevice && bSmaa)
                ApplyToBackBuffer(pDevice);
        }, nSmaaPriority);

        OverlordFix::onDeviceResetEvent() += []()
        {
            ReleaseTargets();
        };
    }
} Smaa;
