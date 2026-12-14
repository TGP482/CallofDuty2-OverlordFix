module;

#include <common.hxx>
#include <atomic>
#include <d3d9.h>

export module internalres;

import common;
import device;
import engine;
import logging;
import settings;
import smaa;

// vidConfig reports the internal size, so every target, the viewport and the 2D layer follow it, and the
// frame buffer becomes a render target of that size in place of the back buffer. Present scales it out
// to the back buffer, which keeps the window's size.

enum ScalingFilter
{
    FILTER_POINT = 0,
    FILTER_BILINEAR = 1,
};

// R_GetDepthStencilSize: windowed it spans the whole desktop rather than the frame.
static constexpr auto szDepthSizePattern = "A1 ? ? ? ? 85 C0 74 18 A1 ? ? ? ? 8B 4C 24 04 8B 15";

// Just past the frame buffer's setup in R_InitRenderTargets.
static constexpr ptrdiff_t nFrameBufferReady = 17;

// Four halvings covers 16x per axis.
static constexpr size_t nMaxHalvings = 4;

template<typename T>
static void SafeRelease(T*& ptr)
{
    if (ptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

struct ScreenVertex
{
    float x, y, z, rhw, u, v;
};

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

    bool Ensure(IDirect3DDevice9* pDevice, UINT w, UINT h, D3DFORMAT eFormat)
    {
        if (pSurface && nWidth == w && nHeight == h)
            return true;

        Release();
        const auto hr = pDevice->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, eFormat, D3DPOOL_DEFAULT, &pTexture,
            nullptr);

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

static std::atomic<int32_t> nWantX = 0;
static std::atomic<int32_t> nWantY = 0;
static std::atomic<int32_t> nFilter = FILTER_BILINEAR;

static std::atomic<bool> bActive = false;
static int32_t nInternalW = 0;
static int32_t nInternalH = 0;

static RenderTarget* pFrameBuffer = nullptr;

// Owned by the engine's frame buffer target, which releases it on Reset and shutdown.
static IDirect3DSurface9* pSubstitute = nullptr;

static IDirect3DDevice9* pOwner = nullptr;
static Target Frame;
static Target Halvings[nMaxHalvings];
static IDirect3DStateBlock9* pStateBlock = nullptr;

// Default pool, so gone before every Reset.
static void ReleaseTargets()
{
    Frame.Release();
    for (auto& stage : Halvings)
        stage.Release();
    SafeRelease(pStateBlock);
}

static void ApplyInternalSize()
{
    auto* pConfig = RendererVidConfig();
    nInternalW = nWantX;
    nInternalH = nWantY;

    const auto bWanted = nInternalW > 0 && nInternalH > 0;
    bActive = pConfig && bWanted && (nInternalW != pConfig->nWidth || nInternalH != pConfig->nHeight);
    if (!bActive)
        return;

    LogInfo("InternalRes: rendering {}x{} for a {}x{} back buffer", nInternalW, nInternalH, pConfig->nWidth,
        pConfig->nHeight);

    pConfig->nWidth = nInternalW;
    pConfig->nHeight = nInternalH;

    // The frame is shown at the display's shape whatever its own, as a non square pixel mode is.
    pConfig->fPixelAspect = static_cast<float>(nInternalH) * pConfig->fAspect / static_cast<float>(nInternalW);
}

static SafetyHookInline* pDepthSizeHook = nullptr;

static void __cdecl DepthSize_Hook(int32_t* pWidth, int32_t* pHeight)
{
    pDepthSizeHook->ccall<void>(pWidth, pHeight);
    if (!bActive)
        return;

    // A depth surface smaller than the frame cannot be bound with it.
    *pWidth = (std::max)(*pWidth, nInternalW);
    *pHeight = (std::max)(*pHeight, nInternalH);
}

static void SubstituteFrameBuffer(SafetyHookContext&)
{
    pSubstitute = nullptr;

    auto* pBackBuffer = pFrameBuffer->pColor;
    auto* pDevice = GameDevice();
    if (!bActive || !pBackBuffer || !pDevice)
        return;

    D3DSURFACE_DESC desc{};
    pBackBuffer->GetDesc(&desc);

    IDirect3DSurface9* pSurface = nullptr;
    const auto hr = pDevice->CreateRenderTarget(nInternalW, nInternalH, desc.Format, desc.MultiSampleType,
        desc.MultiSampleQuality, FALSE, &pSurface, nullptr);

    if (FAILED(hr))
        return LogWarn("InternalRes: the driver refused a {}x{} frame buffer", nInternalW, nInternalH);

    // The engine's own GetBackBuffer reference goes; it releases the substitute in its place.
    pBackBuffer->Release();
    pFrameBuffer->pColor = pSurface;
    pSubstitute = pSurface;
}

static void HookRenderer()
{
    pSubstitute = nullptr;

    auto depthSize = hook::module_pattern(hRenderer, szDepthSizePattern);
    auto renderTargets = hook::module_pattern(hRenderer, szInitRenderTargetsPattern);
    if (depthSize.empty() || renderTargets.empty())
        return LogWarn("InternalRes: render target setup not found");

    pFrameBuffer = *renderTargets.get_first<RenderTarget*>(nFrameBufferOperand);

    // Leaked on purpose, like every renderer hook: the dll can unload under it.
    pDepthSizeHook = new SafetyHookInline(safetyhook::create_inline(depthSize.get_first(), DepthSize_Hook));
    new SafetyHookMid(safetyhook::create_mid(renderTargets.get_first(nFrameBufferReady), SubstituteFrameBuffer));
}

static void SetBlitState(IDirect3DDevice9* pDevice)
{
    pDevice->SetDepthStencilSurface(nullptr);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000F);
    pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_WRAP0, 0);

    pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);

    pDevice->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    pDevice->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
}

static void Blit(IDirect3DDevice9* pDevice, IDirect3DSurface9* pTarget, UINT nWidth, UINT nHeight,
    IDirect3DTexture9* pSource, int32_t nSampleFilter)
{
    pDevice->SetRenderTarget(0, pTarget);
    const D3DVIEWPORT9 viewport{ 0, 0, nWidth, nHeight, 0.0f, 1.0f };
    pDevice->SetViewport(&viewport);

    const auto eFilter = nSampleFilter == FILTER_POINT ? D3DTEXF_POINT : D3DTEXF_LINEAR;
    pDevice->SetTexture(0, pSource);
    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, eFilter);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, eFilter);

    // Half pixel texel centre offset.
    const auto fRight = static_cast<float>(nWidth) - 0.5f;
    const auto fBottom = static_cast<float>(nHeight) - 0.5f;
    const ScreenVertex aVerts[4] =
    {
        { -0.5f,  -0.5f,   0.0f, 1.0f, 0.0f, 0.0f },
        { fRight, -0.5f,   0.0f, 1.0f, 1.0f, 0.0f },
        { -0.5f,  fBottom, 0.0f, 1.0f, 0.0f, 1.0f },
        { fRight, fBottom, 0.0f, 1.0f, 1.0f, 1.0f },
    };
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, aVerts, sizeof(ScreenVertex));

    // The next halving renders into this source.
    pDevice->SetTexture(0, nullptr);
}

static UINT HalfTowards(UINT nSize, UINT nOutput)
{
    return nSize < nOutput * 2 ? nSize : (std::max)(nSize / 2, nOutput);
}

// A bilinear tap only averages a full 2x2 block at half size, so a frame twice the output or more is
// halved through scratch targets first.
static IDirect3DTexture9* Halve(IDirect3DDevice9* pDevice, UINT nOutW, UINT nOutH, D3DFORMAT eFormat)
{
    auto* pSource = Frame.pTexture;
    auto nWidth = Frame.nWidth;
    auto nHeight = Frame.nHeight;

    for (auto& stage : Halvings)
    {
        if (nWidth < nOutW * 2 && nHeight < nOutH * 2)
            break;

        const auto nHalfW = HalfTowards(nWidth, nOutW);
        const auto nHalfH = HalfTowards(nHeight, nOutH);
        if (!stage.Ensure(pDevice, nHalfW, nHalfH, eFormat))
            break;

        Blit(pDevice, stage.pSurface, nHalfW, nHalfH, pSource, FILTER_BILINEAR);
        pSource = stage.pTexture;
        nWidth = nHalfW;
        nHeight = nHalfH;
    }

    return pSource;
}

static bool PrepareFrame(IDirect3DDevice9* pDevice, D3DFORMAT eFormat)
{
    if (pDevice != pOwner)
    {
        ReleaseTargets();
        pOwner = pDevice;
    }

    if (!pStateBlock && FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)))
        return false;

    if (!Frame.Ensure(pDevice, nInternalW, nInternalH, eFormat))
        return false;

    // A multisampled frame resolves on the way.
    return SUCCEEDED(pDevice->StretchRect(pSubstitute, nullptr, Frame.pSurface, nullptr, D3DTEXF_NONE));
}

// A state block does not cover render targets, so those are saved by hand.
static void Resolve(IDirect3DDevice9* pDevice)
{
    IDirect3DSurface9* pBackBuffer = nullptr;
    if (FAILED(pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pBackBuffer)) || !pBackBuffer)
        return;

    D3DSURFACE_DESC desc{};
    pBackBuffer->GetDesc(&desc);

    if (!PrepareFrame(pDevice, desc.Format))
    {
        // Nothing else puts the frame in front of the player.
        pDevice->StretchRect(pSubstitute, nullptr, pBackBuffer, nullptr, D3DTEXF_LINEAR);
        return SafeRelease(pBackBuffer);
    }

    ApplySmaa(pDevice, Frame.pSurface);
    pStateBlock->Capture();

    IDirect3DSurface9* pOldTarget = nullptr;
    IDirect3DSurface9* pOldDepth = nullptr;
    pDevice->GetRenderTarget(0, &pOldTarget);
    pDevice->GetDepthStencilSurface(&pOldDepth);

    const auto bOpenedScene = SUCCEEDED(pDevice->BeginScene());
    SetBlitState(pDevice);
    auto* pSource = Halve(pDevice, desc.Width, desc.Height, desc.Format);
    Blit(pDevice, pBackBuffer, desc.Width, desc.Height, pSource, nFilter);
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

// Ahead of Console Gamma's 50, which grades the finished frame.
static constexpr int nResolvePriority = 10;

class InternalResolution
{
public:
    InternalResolution()
    {
        OverlordFix::onInitEvent() += []()
        {
            BindInt(nWantX, PREF_INTERNALRESOLUTIONX);
            BindInt(nWantY, PREF_INTERNALRESOLUTIONY);
            BindInt(nFilter, PREF_SCALINGFILTER);
        };

        OverlordFix::onRendererLoadEvent() += []()
        {
            HookRenderer();
        };

        OverlordFix::onVidConfigEvent() += []()
        {
            ApplyInternalSize();
        };

        OverlordFix::onPresentEvent().add([]()
        {
            auto* pDevice = GameDevice();
            if (pDevice && pSubstitute && pFrameBuffer->pColor == pSubstitute)
                Resolve(pDevice);
        }, nResolvePriority);

        OverlordFix::onDeviceResetEvent() += []()
        {
            ReleaseTargets();
            pSubstitute = nullptr;
        };
    }
} InternalResolution;
