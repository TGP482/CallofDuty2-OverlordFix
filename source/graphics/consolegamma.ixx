module;

#include <common.hxx>
#include <atomic>
#include <cstring>
#include <vector>
#include <d3d9.h>
#include <d3dcompiler.h>

export module consolegamma;

import common;
import device;
import engine;
import logging;
import settings;

// The Xbox 360 picture, as the xex builds it. R_SetColorMappings (0x82386740) makes the ramp
// pow(i / 255, 1 / r_gamma) and SetGammaRamp's conversion (0x820BA5E0) reads every entry as sRGB
// and encodes it with the BT.709 curve an HD set expects. Both run on the finished frame here, so
// the brightness slider works in borderless and windowed too, where Direct3D 9 ignores the ramp.
static constexpr auto szShader = R"(
sampler Frame : register(s0);
float4 Ramp : register(c0);

float3 DisplayCurve(float3 x)
{
    float3 lin = x > 0.04045 ? pow((x + 0.055) / 1.055, 2.4) : x / 12.92;
    return lin >= 0.018 ? 1.099 * pow(lin, 0.45) - 0.099 : 4.5 * lin;
}

float4 GammaPS(float2 uv : TEXCOORD0) : COLOR0
{
    return float4(DisplayCurve(pow(tex2D(Frame, uv).rgb, Ramp.x)), 1.0);
}
)";

// r_gamma registers at 1.25 on the 360 (0x82389DD8) and 1.0 here, so the PC default lands on the 360's.
// The Call of Duty Classic choice is the Pavlov Fix curve: the same display curve on r_gamma as the PC sets it.
enum Curve
{
    CURVE_OFF,
    CURVE_COD2,
    CURVE_CLASSIC,
};

static constexpr float fCod2GammaScale = 1.25f;
static constexpr float fClassicGammaScale = 1.0f;

static constexpr size_t nSetGammaRampSlot = 21;

struct ScreenVertex
{
    float x, y, z, rhw, u, v;
};

template<typename T>
static void SafeRelease(T*& ptr)
{
    if (ptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

static std::atomic<int32_t> nCurve = CURVE_OFF;

static IDirect3DDevice9* pOwner = nullptr;
static IDirect3DPixelShader9* pShader = nullptr;
static IDirect3DTexture9* pCopy = nullptr;
static IDirect3DSurface9* pCopySurface = nullptr;
static D3DSURFACE_DESC CopyDesc{};
static IDirect3DStateBlock9* pStateBlock = nullptr;
static bool bSetupFailed = false;

// Every device shares d3d9's one implementation, so it is hooked once.
static SafetyHookInline SetGammaRampHook{};

// The pass applies the ramp itself, so the hardware one stays flat while it is on.
static void STDMETHODCALLTYPE SetGammaRamp_Hook(IDirect3DDevice9* pDevice, UINT nSwapChain, DWORD nFlags,
    const D3DGAMMARAMP* pRamp)
{
    if (nCurve == CURVE_OFF)
        return SetGammaRampHook.stdcall<void>(pDevice, nSwapChain, nFlags, pRamp);

    D3DGAMMARAMP identity{};
    for (WORD i = 0; i < 256; i++)
        identity.red[i] = identity.green[i] = identity.blue[i] = static_cast<WORD>(i * 0x101);

    SetGammaRampHook.stdcall<void>(pDevice, nSwapChain, nFlags, &identity);
}

static void EnsureGammaRampHook(IDirect3DDevice9* pDevice)
{
    if (SetGammaRampHook)
        return;

    auto* pEntry = (*reinterpret_cast<void***>(pDevice))[nSetGammaRampSlot];
    SetGammaRampHook = safetyhook::create_inline(pEntry, SetGammaRamp_Hook);
}

// RB_SwapBuffers resends the ramp whenever r_gamma is marked modified.
static void ResendRamp()
{
    if (auto* pGamma = FindDvar("r_gamma"))
        pGamma->bModified = true;
}

// System d3dcompiler, present on every supported Windows.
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

static bool Compile(std::vector<uint8_t>& vCode)
{
    auto pCompile = Compiler();
    if (!pCompile)
        return false;

    ID3DBlob* pCode = nullptr;
    ID3DBlob* pErrors = nullptr;
    const auto hr = pCompile(szShader, strlen(szShader), "consolegamma", nullptr, nullptr, "GammaPS", "ps_2_0",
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

// Default pool, so gone before every Reset.
static void ReleaseTargets()
{
    SafeRelease(pCopySurface);
    SafeRelease(pCopy);
    SafeRelease(pStateBlock);
    CopyDesc = {};
}

static bool EnsureShader(IDirect3DDevice9* pDevice)
{
    if (pDevice != pOwner)
    {
        ReleaseTargets();
        SafeRelease(pShader);
        pOwner = pDevice;
        bSetupFailed = false;
    }

    if (pShader || bSetupFailed)
        return pShader != nullptr;

    std::vector<uint8_t> vCode;
    bSetupFailed = !Compile(vCode)
        || FAILED(pDevice->CreatePixelShader(reinterpret_cast<const DWORD*>(vCode.data()), &pShader));

    if (bSetupFailed)
        LogWarn("ConsoleGamma: shader could not be built");

    return !bSetupFailed;
}

static bool EnsureCopy(IDirect3DDevice9* pDevice, const D3DSURFACE_DESC& desc)
{
    const auto bSameSize = CopyDesc.Width == desc.Width && CopyDesc.Height == desc.Height;
    if (pCopySurface && bSameSize && CopyDesc.Format == desc.Format)
        return true;

    SafeRelease(pCopySurface);
    SafeRelease(pCopy);

    const auto hr = pDevice->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, desc.Format,
        D3DPOOL_DEFAULT, &pCopy, nullptr);

    if (FAILED(hr) || FAILED(pCopy->GetSurfaceLevel(0, &pCopySurface)))
    {
        SafeRelease(pCopy);
        return false;
    }

    CopyDesc = desc;
    return true;
}

static float RampExponent()
{
    const auto* pGamma = FindDvar("r_gamma");
    const auto fGamma = pGamma ? pGamma->fValue : 1.0f;
    const auto fScale = nCurve == CURVE_CLASSIC ? fClassicGammaScale : fCod2GammaScale;
    return 1.0f / (fGamma * fScale);
}

static void SetPassState(IDirect3DDevice9* pDevice)
{
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000F);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);

    pDevice->SetTexture(0, pCopy);
    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

    const float aRamp[4] = { RampExponent(), 0.0f, 0.0f, 0.0f };
    pDevice->SetPixelShaderConstantF(0, aRamp, 1);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    pDevice->SetPixelShader(pShader);
}

static void DrawFullscreen(IDirect3DDevice9* pDevice, const D3DSURFACE_DESC& desc)
{
    // Half pixel texel centre offset.
    const auto fRight = static_cast<float>(desc.Width) - 0.5f;
    const auto fBottom = static_cast<float>(desc.Height) - 0.5f;
    const ScreenVertex aVerts[4] =
    {
        { -0.5f,  -0.5f,   0.0f, 1.0f, 0.0f, 0.0f },
        { fRight, -0.5f,   0.0f, 1.0f, 1.0f, 0.0f },
        { -0.5f,  fBottom, 0.0f, 1.0f, 0.0f, 1.0f },
        { fRight, fBottom, 0.0f, 1.0f, 1.0f, 1.0f },
    };
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, aVerts, sizeof(ScreenVertex));
    pDevice->SetTexture(0, nullptr);
}

static bool PrepareCopy(IDirect3DDevice9* pDevice, IDirect3DSurface9* pBackBuffer, const D3DSURFACE_DESC& desc)
{
    if (!EnsureCopy(pDevice, desc))
        return false;

    if (!pStateBlock && FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)))
        return false;

    // A multisampled back buffer resolves on the way.
    return SUCCEEDED(pDevice->StretchRect(pBackBuffer, nullptr, pCopySurface, nullptr, D3DTEXF_NONE));
}

// A state block does not cover render targets, so those are saved by hand.
static void Apply(IDirect3DDevice9* pDevice)
{
    if (!EnsureShader(pDevice))
        return;

    IDirect3DSurface9* pBackBuffer = nullptr;
    if (FAILED(pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pBackBuffer)) || !pBackBuffer)
        return;

    D3DSURFACE_DESC desc{};
    pBackBuffer->GetDesc(&desc);

    if (!PrepareCopy(pDevice, pBackBuffer, desc))
        return SafeRelease(pBackBuffer);

    pStateBlock->Capture();

    IDirect3DSurface9* pOldTarget = nullptr;
    IDirect3DSurface9* pOldDepth = nullptr;
    pDevice->GetRenderTarget(0, &pOldTarget);
    pDevice->GetDepthStencilSurface(&pOldDepth);

    const auto bOpenedScene = SUCCEEDED(pDevice->BeginScene());
    pDevice->SetDepthStencilSurface(nullptr);
    pDevice->SetRenderTarget(0, pBackBuffer);

    const D3DVIEWPORT9 viewport{ 0, 0, desc.Width, desc.Height, 0.0f, 1.0f };
    pDevice->SetViewport(&viewport);
    SetPassState(pDevice);
    DrawFullscreen(pDevice, desc);

    if (bOpenedScene)
        pDevice->EndScene();

    if (pOldTarget)
        pDevice->SetRenderTarget(0, pOldTarget);
    pDevice->SetDepthStencilSurface(pOldDepth);
    pStateBlock->Apply();

    SafeRelease(pOldDepth);
    SafeRelease(pOldTarget);
    SafeRelease(pBackBuffer);
}

class ConsoleGamma
{
public:
    ConsoleGamma()
    {
        OverlordFix::onInitEvent() += []()
        {
            ApplyAndWatch([]()
            {
                const auto nWanted = OverlordFixSettings.GetInt(PREF_CONSOLEGAMMA);
                const auto nOld = nCurve.exchange(nWanted);
                if ((nOld == CURVE_OFF) != (nWanted == CURVE_OFF))
                    ResendRamp();
            });
        };

        // Ahead of the F10 panel, so the panel keeps its own colours.
        OverlordFix::onPresentEvent().add([]()
        {
            auto* pDevice = GameDevice();
            if (!pDevice)
                return;

            EnsureGammaRampHook(pDevice);
            if (nCurve != CURVE_OFF)
                Apply(pDevice);
        }, 50);

        OverlordFix::onDeviceResetEvent() += []()
        {
            ReleaseTargets();
        };
    }
} ConsoleGamma;
