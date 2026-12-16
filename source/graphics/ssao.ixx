module;

#include <common.hxx>
#include <atomic>
#include <cstring>
#include <vector>
#include <d3d9.h>
#include <d3dcompiler.h>

export module ssao;

import common;
import device;
import engine;
import logging;
import settings;

// Ambient occlusion from the scene depth, multiplied into the frame once the opaque surfaces are drawn and
// before the emissive ones, so smoke, glass, effects and the HUD land on top. Without MSAA the frame
// buffer's depth becomes an INTZ texture to be read back, and the view weapon is whatever sits below the
// 0.2 depth range it is drawn into. A multisampled depth cannot be read, so with MSAA the depth comes from
// $floatz, the engine's own clip space z pass for soft smoke edges, with models in it.

// R_InitRenderTargets past the frame buffer setup, where its depth surface exists and nothing shares it yet.
static constexpr ptrdiff_t nDepthReady = 35;

// RB_DrawSurfsCmd from its start; the command's address is at [esp+4], its draw list kind at +0x10.
static constexpr auto szDrawSurfsPattern = "8B 44 24 04 56 8B 30 0F B7 4E 02 03 CE 89 08 A1";
static constexpr ptrdiff_t nCommandKind = 0x10;

// The emissive techniques, plain and feathered, each with no fog, linear fog and exp fog.
static constexpr int32_t nKindEmissiveFirst = 0x15;
static constexpr int32_t nKindEmissiveLast = 0x1A;

// The backend's current viewParms, read where the view weapon's depth hack is undone.
static constexpr auto szViewParmsPattern = "8B 15 ? ? ? ? 8B 0D ? ? ? ? 69 D2 D0 0C 00 00 D9 81 C0 00 00 00";
static constexpr ptrdiff_t nViewParmsOperand = 8;

// viewParms projection: x and y scale, and z's offset, which is the near plane times 0.9995.
static constexpr ptrdiff_t nProjectionX = 0x88;
static constexpr ptrdiff_t nProjectionY = 0x9C;
static constexpr ptrdiff_t nProjectionZ = 0xC0;
static constexpr float fProjectionZScale = 0.9995f;

// $floatz in the render target table, built while r_zFeather is on at renderer start.
static constexpr ptrdiff_t nFloatZTarget = 6;

// Clip space z in $floatz: the view weapon is nearer than this, the cleared sky far past the other.
static constexpr float fFloatZViewWeapon = 32.0f;
static constexpr float fFloatZSky = 100000.0f;

static constexpr D3DFORMAT eIntz = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));

// World units.
static constexpr float fRadius = 32.0f;
static constexpr float fStrength = 0.6f;

template<typename T>
static void SafeRelease(T*& ptr)
{
    if (ptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

// SAO with 16 spiral taps, then a depth aware 9 tap blur each way; the second one multiplies into the frame.
static constexpr const char* szShaders = R"(
sampler2D Depth : register(s0);
sampler2D Occlusion : register(s1);

float4 Pixel : register(c0);
float4 View : register(c1);
float4 Blur : register(c2);
float4 HalfPixel : register(c3);
float4 DepthScale : register(c4);
float4 FloatZ : register(c5);

static const float ViewWeapon = 0.2;
static const float Sky = 0.9994;

void FullscreenVS(float2 corner : POSITION, out float4 pos : POSITION, out float2 uv : TEXCOORD0)
{
    uv = corner;
    pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0) + HalfPixel.xy, 0.0, 1.0);
}

float RawDepth(float2 uv)
{
    return tex2Dlod(Depth, float4(uv * DepthScale.xy, 0.0, 0.0)).r;
}

bool IsViewWeapon(float d)
{
    return FloatZ.x > 0.0 ? d < FloatZ.y : d < ViewWeapon;
}

bool IsSky(float d)
{
    return FloatZ.x > 0.0 ? d > FloatZ.z : d > Sky;
}

float ViewZ(float d)
{
    return FloatZ.x > 0.0 ? d / 0.9995 + View.z : View.z / (1.0 - min(d, Sky) / 0.9995);
}

float3 ViewPos(float2 uv)
{
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    return float3(ndc * View.xy, 1.0) * ViewZ(RawDepth(uv));
}

float4 OcclusionPS(float2 uv : TEXCOORD0, float2 vpos : VPOS) : COLOR0
{
    float d = RawDepth(uv);
    if (IsViewWeapon(d) || IsSky(d))
        return 1.0;

    float3 c = ViewPos(uv);
    float3 l = ViewPos(uv - float2(Pixel.x, 0.0));
    float3 r = ViewPos(uv + float2(Pixel.x, 0.0));
    float3 b = ViewPos(uv - float2(0.0, Pixel.y));
    float3 t = ViewPos(uv + float2(0.0, Pixel.y));
    float3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    float3 dy = abs(t.z - c.z) < abs(c.z - b.z) ? t - c : c - b;
    float3 n = normalize(cross(dy, dx));
    n = dot(n, c) > 0.0 ? -n : n;

    float2 rad = View.w * 0.5 / (c.z * View.xy);
    float scale = min(1.0, 0.2 / max(rad.x, rad.y));
    rad *= scale;
    float radius = View.w * scale;

    float phi = 6.2831853 * frac(52.9829189 * frac(dot(vpos, float2(0.06711056, 0.00583715))));
    float a = 0.0;

    [loop]
    for (int i = 0; i < 16; i++)
    {
        float f = (i + 0.5) / 16.0;
        float g = f * 43.982297 + phi;
        float2 q = uv + float2(cos(g), sin(g)) * rad * f;
        if (IsViewWeapon(RawDepth(q)))
            continue;

        float3 v = (ViewPos(q) - c) / radius;
        float vv = dot(v, v);
        float w = max(1.0 - vv, 0.0);
        a += w * w * w * max((dot(v, n) - 0.05) / (vv + 0.01), 0.0);
    }

    return max(0.0, 1.0 - a * 0.25);
}

float4 BlurPS(float2 uv : TEXCOORD0) : COLOR0
{
    float c = ViewZ(RawDepth(uv));
    float sum = 0.0;
    float weight = 0.0;

    [unroll]
    for (int i = -4; i <= 4; i++)
    {
        float2 t = uv + Blur.xy * i;
        float q = exp(-i * i * 0.08) * max(0.0, 1.0 - abs(ViewZ(RawDepth(t)) - c) / (c * 0.05));
        sum += tex2Dlod(Occlusion, float4(t, 0.0, 0.0)).r * q;
        weight += q;
    }

    return lerp(1.0, sum / max(weight, 0.0001), Blur.z);
}
)";

enum Shader
{
    SHADER_OCCLUSION,
    SHADER_BLUR,
    SHADER_COUNT,
};

static constexpr const char* aPixelEntries[SHADER_COUNT] = { "OcclusionPS", "BlurPS" };

struct Target
{
    IDirect3DTexture9* pTexture = nullptr;
    IDirect3DSurface9* pSurface = nullptr;
    UINT nWidth = 0;
    UINT nHeight = 0;

    void Release()
    {
        SafeRelease(pSurface);
        SafeRelease(pTexture);
        nWidth = 0;
        nHeight = 0;
    }

    bool Ensure(IDirect3DDevice9* pDevice, UINT w, UINT h)
    {
        if (pSurface && nWidth == w && nHeight == h)
            return true;

        Release();
        const auto hr = pDevice->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
            &pTexture, nullptr);

        if (FAILED(hr) || FAILED(pTexture->GetSurfaceLevel(0, &pSurface)))
        {
            Release();
            return false;
        }

        nWidth = w;
        nHeight = h;
        return true;
    }
};

static std::atomic<bool> bSsao = false;
static bool bAppliedThisFrame = false;

static RenderTarget* pFrameBuffer = nullptr;
static uint8_t** ppViewParms = nullptr;

// Kept alive by the frame buffer's depth surface, which the engine owns and releases on Reset.
static IDirect3DTexture9* pDepthTexture = nullptr;
static bool bFloatZ = false;

// What this frame's passes read: the INTZ depth or $floatz.
static IDirect3DTexture9* pSourceDepth = nullptr;

static IDirect3DDevice9* pOwner = nullptr;
static IDirect3DVertexShader9* pVertexShader = nullptr;
static IDirect3DPixelShader9* aPixelShaders[SHADER_COUNT]{};
static Target Occlusion;
static Target Blurred;
static IDirect3DStateBlock9* pStateBlock = nullptr;
static bool bSetupFailed = false;

// Default pool, so gone before every Reset.
static void ReleaseTargets()
{
    Occlusion.Release();
    Blurred.Release();
    SafeRelease(pStateBlock);
}

static void ReleaseAll()
{
    ReleaseTargets();
    for (auto*& pShader : aPixelShaders)
        SafeRelease(pShader);
    SafeRelease(pVertexShader);
}

static bool IntzSupported(IDirect3DDevice9* pDevice)
{
    IDirect3D9* pD3D = nullptr;
    D3DDEVICE_CREATION_PARAMETERS params{};
    D3DDISPLAYMODE mode{};
    if (FAILED(pDevice->GetDirect3D(&pD3D)) || FAILED(pDevice->GetCreationParameters(&params))
        || FAILED(pDevice->GetDisplayMode(0, &mode)))
    {
        SafeRelease(pD3D);
        return false;
    }

    const auto hr = pD3D->CheckDeviceFormat(params.AdapterOrdinal, params.DeviceType, mode.Format,
        D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_TEXTURE, eIntz);
    SafeRelease(pD3D);
    return SUCCEEDED(hr);
}

static void ReadableDepth(SafetyHookContext&)
{
    pDepthTexture = nullptr;
    bFloatZ = false;

    auto* pDepth = pFrameBuffer->pDepthStencil;
    auto* pDevice = GameDevice();
    if (!bSsao || !pDepth || !pDevice)
        return;

    D3DSURFACE_DESC desc{};
    pDepth->GetDesc(&desc);
    if (desc.MultiSampleType != D3DMULTISAMPLE_NONE)
    {
        bFloatZ = true;
        return;
    }

    if (!IntzSupported(pDevice))
        return;

    IDirect3DTexture9* pTexture = nullptr;
    IDirect3DSurface9* pSurface = nullptr;
    const auto hr = pDevice->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_DEPTHSTENCIL, eIntz,
        D3DPOOL_DEFAULT, &pTexture, nullptr);

    if (FAILED(hr) || FAILED(pTexture->GetSurfaceLevel(0, &pSurface)))
    {
        SafeRelease(pTexture);
        return;
    }

    // The surface keeps its texture alive, and the engine releases the surface like its own depth.
    pTexture->Release();
    pDepth->Release();
    pFrameBuffer->pDepthStencil = pSurface;
    pDepthTexture = pTexture;
}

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
    if (!pCompile)
        return false;

    ID3DBlob* pCode = nullptr;
    ID3DBlob* pErrors = nullptr;
    const auto hr = pCompile(szShaders, strlen(szShaders), "ssao", nullptr, nullptr, szEntry, szProfile,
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

static bool CreateShaders(IDirect3DDevice9* pDevice)
{
    std::vector<uint8_t> vVertex;
    if (!Compile("FullscreenVS", "vs_3_0", vVertex)
        || FAILED(pDevice->CreateVertexShader(reinterpret_cast<const DWORD*>(vVertex.data()), &pVertexShader)))
        return false;

    for (int i = 0; i < SHADER_COUNT; i++)
    {
        std::vector<uint8_t> vPixel;
        if (!Compile(aPixelEntries[i], "ps_3_0", vPixel)
            || FAILED(pDevice->CreatePixelShader(reinterpret_cast<const DWORD*>(vPixel.data()), &aPixelShaders[i])))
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

    if (pVertexShader || bSetupFailed)
        return !bSetupFailed;

    bSetupFailed = !CreateShaders(pDevice);
    LogInfo("Ssao: shaders {}", bSetupFailed ? "failed" : "ready");

    return !bSetupFailed;
}

static float ViewParm(ptrdiff_t nOffset)
{
    return *reinterpret_cast<const float*>(*ppViewParms + nOffset);
}

// Windowed, the depth surface spans the desktop and the frame only uses its top left corner.
static void SetDepthScale(IDirect3DDevice9* pDevice, float fWidth, float fHeight)
{
    D3DSURFACE_DESC depth{};
    pSourceDepth->GetLevelDesc(0, &depth);
    const float aScale[4] = { fWidth / static_cast<float>(depth.Width), fHeight / static_cast<float>(depth.Height),
        0.0f, 0.0f };
    pDevice->SetPixelShaderConstantF(4, aScale, 1);
}

static void SetPassState(IDirect3DDevice9* pDevice, UINT nWidth, UINT nHeight)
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

    for (DWORD i = 0; i < 2; i++)
    {
        pDevice->SetSamplerState(i, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        pDevice->SetSamplerState(i, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        pDevice->SetSamplerState(i, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        pDevice->SetSamplerState(i, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        pDevice->SetSamplerState(i, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        pDevice->SetSamplerState(i, D3DSAMP_SRGBTEXTURE, FALSE);
    }

    const auto fWidth = static_cast<float>(nWidth);
    const auto fHeight = static_cast<float>(nHeight);
    const auto fNear = -ViewParm(nProjectionZ) / fProjectionZScale;

    const float aPixel[4] = { 1.0f / fWidth, 1.0f / fHeight, fWidth, fHeight };
    const float aView[4] = { 1.0f / ViewParm(nProjectionX), 1.0f / ViewParm(nProjectionY), fNear, fRadius };
    // D3D9 samples texel corners; half a pixel moves the triangle onto centres.
    const float aHalfPixel[4] = { -1.0f / fWidth, 1.0f / fHeight, 0.0f, 0.0f };
    pDevice->SetPixelShaderConstantF(0, aPixel, 1);
    pDevice->SetPixelShaderConstantF(1, aView, 1);
    SetDepthScale(pDevice, fWidth, fHeight);
    pDevice->SetVertexShaderConstantF(3, aHalfPixel, 1);

    const float aFloatZ[4] = { bFloatZ ? 1.0f : 0.0f, fFloatZViewWeapon, fFloatZSky, 0.0f };
    pDevice->SetPixelShaderConstantF(5, aFloatZ, 1);

    pDevice->SetTexture(0, pSourceDepth);
    pDevice->SetVertexShader(pVertexShader);
    pDevice->SetFVF(D3DFVF_XYZ);
}

static void Draw(IDirect3DDevice9* pDevice, Shader eShader, IDirect3DSurface9* pTarget)
{
    pDevice->SetRenderTarget(0, pTarget);
    pDevice->SetPixelShader(aPixelShaders[eShader]);

    const float aTriangle[3][3] = { { 0.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 0.0f, 2.0f, 0.0f } };
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, aTriangle, sizeof(aTriangle[0]));
}

static void DrawBlur(IDirect3DDevice9* pDevice, IDirect3DTexture9* pSource, IDirect3DSurface9* pTarget,
    float fStepX, float fStepY, float fBlend)
{
    const float aBlur[4] = { fStepX, fStepY, fBlend, 0.0f };
    pDevice->SetPixelShaderConstantF(2, aBlur, 1);
    pDevice->SetTexture(1, pSource);
    Draw(pDevice, SHADER_BLUR, pTarget);
    pDevice->SetTexture(1, nullptr);
}

static void DrawPasses(IDirect3DDevice9* pDevice, IDirect3DSurface9* pFrame, UINT nWidth, UINT nHeight)
{
    SetPassState(pDevice, nWidth, nHeight);
    Draw(pDevice, SHADER_OCCLUSION, Occlusion.pSurface);

    const auto fStepX = 1.0f / static_cast<float>(nWidth);
    const auto fStepY = 1.0f / static_cast<float>(nHeight);
    DrawBlur(pDevice, Occlusion.pTexture, Blurred.pSurface, fStepX, 0.0f, 1.0f);

    // Frame times occlusion.
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR);
    pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN
        | D3DCOLORWRITEENABLE_BLUE);
    DrawBlur(pDevice, Blurred.pTexture, pFrame, 0.0f, fStepY, fStrength);

    pDevice->SetTexture(0, nullptr);
}

// Logs the first time the state block puts stream 0 back wrong.
static void CheckStream(IDirect3DDevice9* pDevice, IDirect3DVertexBuffer9* pOldVertices, UINT nOldOffset, UINT nOldStride)
{
    static bool bLogged = false;
    if (bLogged)
        return;

    IDirect3DVertexBuffer9* pVertices = nullptr;
    UINT nOffset = 0;
    UINT nStride = 0;
    pDevice->GetStreamSource(0, &pVertices, &nOffset, &nStride);

    const auto bSameBuffer = pVertices == pOldVertices;
    bLogged = !bSameBuffer || nOffset != nOldOffset || nStride != nOldStride;
    if (bLogged)
        LogInfo("Ssao: stream 0 wrong, same buffer {}, offset {} was {}, stride {} was {}", bSameBuffer, nOffset, nOldOffset, nStride, nOldStride);

    SafeRelease(pVertices);
}

// Runs in the backend, between the scene's opaque and emissive lists.
static void Apply(IDirect3DDevice9* pDevice, IDirect3DSurface9* pFrame)
{
    D3DSURFACE_DESC desc{};
    pFrame->GetDesc(&desc);

    const bool bReady = EnsureSetup(pDevice)
        && Occlusion.Ensure(pDevice, desc.Width, desc.Height)
        && Blurred.Ensure(pDevice, desc.Width, desc.Height)
        && (pStateBlock || SUCCEEDED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)));

    if (!bReady)
        return;

    pStateBlock->Capture();

    // A state block does not cover render targets.
    IDirect3DSurface9* pOldDepth = nullptr;
    pDevice->GetDepthStencilSurface(&pOldDepth);

    // The block can put stream 0 back wrong, and the engine never rebinds a buffer it thinks is still set.
    IDirect3DVertexBuffer9* pOldVertices = nullptr;
    UINT nOldOffset = 0;
    UINT nOldStride = 0;
    pDevice->GetStreamSource(0, &pOldVertices, &nOldOffset, &nOldStride);

    DrawPasses(pDevice, pFrame, desc.Width, desc.Height);

    // Before the state block: SetRenderTarget resets the viewport the block puts back.
    pDevice->SetRenderTarget(0, pFrame);
    pDevice->SetDepthStencilSurface(pOldDepth);
    pStateBlock->Apply();
    CheckStream(pDevice, pOldVertices, nOldOffset, nOldStride);
    pDevice->SetStreamSource(0, pOldVertices, nOldOffset, nOldStride);

    SafeRelease(pOldVertices);
    SafeRelease(pOldDepth);
}

static bool IsFrameBufferBound(IDirect3DDevice9* pDevice)
{
    IDirect3DSurface9* pCurrent = nullptr;
    if (FAILED(pDevice->GetRenderTarget(0, &pCurrent)) || !pCurrent)
        return false;

    const auto bFrame = pCurrent == pFrameBuffer->pColor;
    pCurrent->Release();
    return bFrame;
}

// The engine holds the texture through its surface.
static IDirect3DTexture9* FloatZTexture()
{
    auto* pSurface = pFrameBuffer[nFloatZTarget].pColor;
    IDirect3DTexture9* pTexture = nullptr;
    if (pSurface && SUCCEEDED(pSurface->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&pTexture))))
        pTexture->Release();

    return pTexture;
}

static void DrawSurfs_Hook(SafetyHookContext& ctx)
{
    pSourceDepth = bFloatZ ? FloatZTexture() : pDepthTexture;
    if (!pSourceDepth || bAppliedThisFrame)
        return;

    const auto* pCommand = **reinterpret_cast<uint8_t***>(ctx.esp + 4);
    const auto nKind = *reinterpret_cast<const int32_t*>(pCommand + nCommandKind);
    if (nKind < nKindEmissiveFirst || nKind > nKindEmissiveLast)
        return;

    auto* pDevice = GameDevice();
    if (!pDevice || !IsFrameBufferBound(pDevice))
        return;

    bAppliedThisFrame = true;
    Apply(pDevice, pFrameBuffer->pColor);
}

// r_zFeather builds $floatz and r_depthPrepassModels puts models in it, as Soften Smoke Edges Everything.
static void NeedFloatZ(Dvar* pDvar)
{
    if (OverlordFixSettings.GetInt(PREF_SSAO) && OverlordFixSettings.GetInt(PREF_MSAA) > 1)
        pDvar->nValue = 1;
}

static void HookRenderer()
{
    pDepthTexture = nullptr;
    bFloatZ = false;

    auto renderTargets = hook::module_pattern(hRenderer, szInitRenderTargetsPattern);
    auto drawSurfs = hook::module_pattern(hRenderer, szDrawSurfsPattern);
    auto viewParms = hook::module_pattern(hRenderer, szViewParmsPattern);
    if (renderTargets.empty() || drawSurfs.empty() || viewParms.empty())
        return;

    pFrameBuffer = *renderTargets.get_first<RenderTarget*>(nFrameBufferOperand);
    ppViewParms = *viewParms.get_first<uint8_t**>(nViewParmsOperand);

    // Leaked on purpose, like every renderer hook: the dll can unload under it.
    new SafetyHookMid(safetyhook::create_mid(renderTargets.get_first(nDepthReady), ReadableDepth));
    new SafetyHookMid(safetyhook::create_mid(drawSurfs.get_first(), DrawSurfs_Hook));
}

class Ssao
{
public:
    Ssao()
    {
        ApplyToDvar("r_zFeather", NeedFloatZ);
        ApplyToDvar("r_depthPrepassModels", NeedFloatZ);

        OverlordFix::onInitEvent() += []()
        {
            BindBool(bSsao, PREF_SSAO);
        };

        OverlordFix::onRendererLoadEvent() += []()
        {
            HookRenderer();
        };

        OverlordFix::onPresentEvent() += []()
        {
            bAppliedThisFrame = false;
        };

        OverlordFix::onDeviceResetEvent() += []()
        {
            ReleaseTargets();
            pDepthTexture = nullptr;
            pSourceDepth = nullptr;
        };
    }
} Ssao;
