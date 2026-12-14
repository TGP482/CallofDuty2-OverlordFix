module;

#include <common.hxx>
#include <atomic>
#include <d3d9.h>

export module device;

import common;

// Vtable slots, from d3d9.h's interface order.
static constexpr size_t nCreateDeviceSlot = 16;
static constexpr size_t nResetSlot = 16;
static constexpr size_t nSwapChainPresentSlot = 3;

using Direct3DCreate9_t = IDirect3D9*(WINAPI*)(UINT nSdkVersion);
using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
    D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using Reset_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);

static SafetyHookInline Direct3DCreate9Hook{};
static SafetyHookInline CreateDeviceHook{};
static SafetyHookInline ResetHook{};
static SafetyHookInline PresentHook{};

static std::atomic<IDirect3DDevice9*> pGameDevice = nullptr;

export IDirect3DDevice9* GameDevice()
{
    return pGameDevice;
}

static void* VtableEntry(void* pInterface, size_t nSlot)
{
    return (*static_cast<void***>(pInterface))[nSlot];
}

// RB_SwapBuffers presents through the window's swap chain, never the device.
static HRESULT STDMETHODCALLTYPE Present_Hook(IDirect3DSwapChain9* pSwapChain, const RECT* pSource, const RECT* pDest,
    HWND hOverride, const RGNDATA* pDirty, DWORD nFlags)
{
    OverlordFix::onPresentEvent().executeAll();
    return PresentHook.stdcall<HRESULT>(pSwapChain, pSource, pDest, hOverride, pDirty, nFlags);
}

static HRESULT STDMETHODCALLTYPE Reset_Hook(IDirect3DDevice9* pDevice, D3DPRESENT_PARAMETERS* pParams)
{
    if (pDevice == pGameDevice)
        OverlordFix::onDeviceResetEvent().executeAll();

    return ResetHook.stdcall<HRESULT>(pDevice, pParams);
}

// Every device shares d3d9's one implementation, so its functions are hooked once.
static HRESULT STDMETHODCALLTYPE CreateDevice_Hook(IDirect3D9* pD3D, UINT nAdapter, D3DDEVTYPE eType, HWND hFocus,
    DWORD nFlags, D3DPRESENT_PARAMETERS* pParams, IDirect3DDevice9** ppDevice)
{
    const auto hr = CreateDeviceHook.stdcall<HRESULT>(pD3D, nAdapter, eType, hFocus, nFlags, pParams, ppDevice);
    if (FAILED(hr) || !ppDevice || !*ppDevice)
        return hr;

    pGameDevice = *ppDevice;

    IDirect3DSwapChain9* pSwapChain = nullptr;
    if (!PresentHook && SUCCEEDED((*ppDevice)->GetSwapChain(0, &pSwapChain)) && pSwapChain)
    {
        ResetHook = safetyhook::create_inline(VtableEntry(*ppDevice, nResetSlot), Reset_Hook);
        PresentHook = safetyhook::create_inline(VtableEntry(pSwapChain, nSwapChainPresentSlot), Present_Hook);
        pSwapChain->Release();
    }

    return hr;
}

static IDirect3D9* WINAPI Direct3DCreate9_Hook(UINT nSdkVersion)
{
    auto* pD3D = Direct3DCreate9Hook.stdcall<IDirect3D9*>(nSdkVersion);

    if (pD3D && !CreateDeviceHook)
        CreateDeviceHook = safetyhook::create_inline(VtableEntry(pD3D, nCreateDeviceSlot), CreateDevice_Hook);

    return pD3D;
}

static void HookD3D9()
{
    auto* pCreate = GetProcAddress(GetModuleHandleW(L"d3d9.dll"), "Direct3DCreate9");
    if (pCreate && !Direct3DCreate9Hook)
        Direct3DCreate9Hook = safetyhook::create_inline(pCreate, Direct3DCreate9_Hook);
}

class Device
{
public:
    Device()
    {
        OverlordFix::onInitEvent() += []()
        {
            CallbackHandler::RegisterCallback(L"d3d9.dll", HookD3D9);
        };
    }
} Device;
