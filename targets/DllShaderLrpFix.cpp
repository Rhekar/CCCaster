#include "DllShaderLrpFix.hpp"
#include "ShaderLrpRewrite.hpp"
#include "Logger.hpp"

#include <windows.h>
#include <d3d9.h>
#include <MinHook.h>

#include <vector>

namespace DllShaderLrpFix
{

namespace
{

// Vtable slots, counted from d3d9.h
const size_t CreateDeviceSlot = 16;       // IDirect3D9
const size_t CreatePixelShaderSlot = 106; // IDirect3DDevice9

typedef IDirect3D9 *( WINAPI *Direct3DCreate9Fn ) ( UINT );
typedef HRESULT ( STDMETHODCALLTYPE *CreateDeviceFn ) ( IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD,
                                                        D3DPRESENT_PARAMETERS *, IDirect3DDevice9 ** );
typedef HRESULT ( STDMETHODCALLTYPE *CreatePixelShaderFn ) ( IDirect3DDevice9 *, const DWORD *,
                                                             IDirect3DPixelShader9 ** );

Direct3DCreate9Fn originalDirect3DCreate9 = 0;
CreateDeviceFn originalCreateDevice = 0;
CreatePixelShaderFn originalCreatePixelShader = 0;
unsigned rewrittenShaders = 0;

bool hook ( void *target, void *detour, void **original, const char *name )
{
    MH_STATUS status = MH_CreateHook ( target, detour, original );
    if ( status == MH_OK )
        status = MH_EnableHook ( target );

    if ( status != MH_OK )
    {
        LOG ( "lrp fix: hooking %s failed: %s", name, MH_StatusString ( status ) );
        return false;
    }
    return true;
}

void *vtableEntry ( void *object, size_t slot )
{
    return ( *reinterpret_cast<void ***> ( object ) ) [slot];
}

HRESULT STDMETHODCALLTYPE createPixelShader ( IDirect3DDevice9 *device, const DWORD *code,
                                              IDirect3DPixelShader9 **shader )
{
    std::vector<uint32_t> rewritten;

    if ( code && rewriteShaderLrp ( reinterpret_cast<const uint32_t *> ( code ), rewritten ) )
    {
        LOG ( "lrp fix: rewrote pixel shader %u", ++rewrittenShaders );
        return originalCreatePixelShader ( device, reinterpret_cast<const DWORD *> ( &rewritten[0] ), shader );
    }

    return originalCreatePixelShader ( device, code, shader );
}

HRESULT STDMETHODCALLTYPE createDevice ( IDirect3D9 *d3d, UINT adapter, D3DDEVTYPE type, HWND window,
                                         DWORD flags, D3DPRESENT_PARAMETERS *params, IDirect3DDevice9 **device )
{
    const HRESULT result = originalCreateDevice ( d3d, adapter, type, window, flags, params, device );

    // Every device shares one implementation, so hooking it once covers them all
    if ( SUCCEEDED ( result ) && !originalCreatePixelShader )
        hook ( vtableEntry ( *device, CreatePixelShaderSlot ), ( void * ) createPixelShader,
               ( void ** ) &originalCreatePixelShader, "CreatePixelShader" );

    return result;
}

IDirect3D9 *WINAPI direct3DCreate9 ( UINT version )
{
    IDirect3D9 *d3d = originalDirect3DCreate9 ( version );

    if ( d3d && !originalCreateDevice )
        hook ( vtableEntry ( d3d, CreateDeviceSlot ), ( void * ) createDevice,
               ( void ** ) &originalCreateDevice, "IDirect3D9::CreateDevice" );

    return d3d;
}

} // namespace

void install()
{
    // The game imports d3d9.dll, so it is loaded before hook.dll
    HMODULE d3d9 = GetModuleHandleA ( "d3d9.dll" );
    void *create = d3d9 ? ( void * ) GetProcAddress ( d3d9, "Direct3DCreate9" ) : 0;

    if ( !create )
    {
        LOG ( "lrp fix: d3d9.dll not loaded; not installed" );
        return;
    }

    const MH_STATUS status = MH_Initialize();
    if ( status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED )
    {
        LOG ( "lrp fix: MinHook initialize failed: %s", MH_StatusString ( status ) );
        return;
    }

    if ( hook ( create, ( void * ) direct3DCreate9, ( void ** ) &originalDirect3DCreate9, "Direct3DCreate9" ) )
        LOG ( "lrp fix: installed" );
}

} // namespace DllShaderLrpFix
