#include "DllRtHazard.hpp"
#include "Logger.hpp"

#include <windows.h>
#include <d3d9.h>
#include <MinHook.h>

#include <cstring>

using namespace std;

// IDirect3DDevice9 vtable slots
#define VT_SET_RENDER_TARGET    ( 37 )
#define VT_SET_TEXTURE          ( 65 )
#define VT_DRAW_PRIMITIVE       ( 81 )
#define VT_DRAW_INDEXED         ( 82 )
#define VT_DRAW_PRIMITIVE_UP    ( 83 )
#define VT_DRAW_INDEXED_UP      ( 84 )

// IID_IDirect3DBaseTexture9, spelled out because the dxguid library is not linked
static const GUID IidBaseTexture9 = { 0x580CA87E, 0x1D3C, 0x4D54, { 0x99, 0x1D, 0xB7, 0xD3, 0xE3, 0xC2, 0x98, 0xCE } };

#define NUM_STAGES ( 16 )
#define NUM_TARGETS ( 4 )

namespace
{

typedef HRESULT ( __stdcall *SetRenderTargetFn ) ( IDirect3DDevice9 *, DWORD, IDirect3DSurface9 * );
typedef HRESULT ( __stdcall *SetTextureFn ) ( IDirect3DDevice9 *, DWORD, IDirect3DBaseTexture9 * );
typedef HRESULT ( __stdcall *DrawPrimitiveFn ) ( IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, UINT );
typedef HRESULT ( __stdcall *DrawIndexedFn ) ( IDirect3DDevice9 *, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT );
typedef HRESULT ( __stdcall *DrawPrimitiveUPFn ) ( IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, const void *, UINT );
typedef HRESULT ( __stdcall *DrawIndexedUPFn ) ( IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *,
        D3DFORMAT, const void *, UINT );

static SetRenderTargetFn oSetRenderTarget = 0;
static SetTextureFn oSetTexture = 0;
static DrawPrimitiveFn oDrawPrimitive = 0;
static DrawIndexedFn oDrawIndexed = 0;
static DrawPrimitiveUPFn oDrawPrimitiveUP = 0;
static DrawIndexedUPFn oDrawIndexedUP = 0;

static IDirect3DDevice9 *gameDevice = 0;

// What the game has bound. Raw pointers that are only ever compared, never used, so a stale one can at worst cause an
// unneeded copy.
static IDirect3DBaseTexture9 *boundTexture[NUM_STAGES];
static IDirect3DBaseTexture9 *targetTexture[NUM_TARGETS];   // the texture that owns each bound target, 0 if none
static IDirect3DSurface9 *targetSurface[NUM_TARGETS];
static int numTargetTextures = 0;

// One copy per target slot, same size and format as the target
struct Copy
{
    IDirect3DTexture9 *texture;
    IDirect3DSurface9 *surface;
    UINT width, height;
    D3DFORMAT format;
};

static Copy copies[NUM_TARGETS];

static void releaseCopies()
{
    for ( Copy& copy : copies )
    {
        if ( copy.surface )
            copy.surface->Release();

        if ( copy.texture )
            copy.texture->Release();

        copy = Copy();
    }
}

static IDirect3DBaseTexture9 *textureOwning ( IDirect3DSurface9 *surface )
{
    if ( !surface )
        return 0;

    void *container = 0;

    if ( FAILED ( surface->GetContainer ( IidBaseTexture9, &container ) ) || !container )
        return 0;

    // Only compared by address
    ( ( IUnknown * ) container )->Release();
    return ( IDirect3DBaseTexture9 * ) container;
}

static void countTargetTextures()
{
    numTargetTextures = 0;

    for ( IDirect3DBaseTexture9 *texture : targetTexture )
        if ( texture )
            ++numTargetTextures;
}

static bool prepareCopy ( IDirect3DDevice9 *device, int slot )
{
    D3DSURFACE_DESC desc;

    if ( FAILED ( targetSurface[slot]->GetDesc ( &desc ) ) )
        return false;

    Copy& copy = copies[slot];

    if ( !copy.texture || copy.width != desc.Width || copy.height != desc.Height || copy.format != desc.Format )
    {
        if ( copy.surface )
            copy.surface->Release();

        if ( copy.texture )
            copy.texture->Release();

        copy = Copy();

        if ( FAILED ( device->CreateTexture ( desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET, desc.Format,
                                              D3DPOOL_DEFAULT, &copy.texture, 0 ) ) || !copy.texture )
        {
            copy = Copy();
            return false;
        }

        if ( FAILED ( copy.texture->GetSurfaceLevel ( 0, &copy.surface ) ) || !copy.surface )
        {
            copy.texture->Release();
            copy = Copy();
            return false;
        }

        copy.width = desc.Width;
        copy.height = desc.Height;
        copy.format = desc.Format;
    }

    return SUCCEEDED ( device->StretchRect ( targetSurface[slot], 0, copy.surface, 0, D3DTEXF_NONE ) );
}

// Samplers that were pointed at a copy for the current draw
struct Swap
{
    int stage;
    IDirect3DBaseTexture9 *original;
};

static Swap swaps[NUM_STAGES];
static int numSwaps = 0;

static void beforeDraw ( IDirect3DDevice9 *device )
{
    numSwaps = 0;

    if ( device != gameDevice || !numTargetTextures )
        return;

    bool copied[NUM_TARGETS] = {};

    for ( int stage = 0; stage < NUM_STAGES; ++stage )
    {
        IDirect3DBaseTexture9 *texture = boundTexture[stage];

        if ( !texture )
            continue;

        for ( int slot = 0; slot < NUM_TARGETS; ++slot )
        {
            if ( targetTexture[slot] != texture )
                continue;

            if ( !copied[slot] )
            {
                if ( !prepareCopy ( device, slot ) )
                    break;

                copied[slot] = true;
            }

            if ( SUCCEEDED ( oSetTexture ( device, stage, copies[slot].texture ) ) )
                swaps[numSwaps++] = { stage, texture };

            break;
        }
    }
}

static void afterDraw ( IDirect3DDevice9 *device )
{
    for ( int i = 0; i < numSwaps; ++i )
        oSetTexture ( device, swaps[i].stage, swaps[i].original );

    numSwaps = 0;
}

static HRESULT __stdcall hkSetRenderTarget ( IDirect3DDevice9 *device, DWORD index, IDirect3DSurface9 *surface )
{
    const HRESULT result = oSetRenderTarget ( device, index, surface );

    if ( SUCCEEDED ( result ) && device == gameDevice && index < NUM_TARGETS )
    {
        targetSurface[index] = surface;
        targetTexture[index] = textureOwning ( surface );
        countTargetTextures();
    }

    return result;
}

static HRESULT __stdcall hkSetTexture ( IDirect3DDevice9 *device, DWORD stage, IDirect3DBaseTexture9 *texture )
{
    const HRESULT result = oSetTexture ( device, stage, texture );

    if ( SUCCEEDED ( result ) && device == gameDevice && stage < NUM_STAGES )
        boundTexture[stage] = texture;

    return result;
}

static HRESULT __stdcall hkDrawPrimitive ( IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, UINT start, UINT count )
{
    beforeDraw ( device );
    const HRESULT result = oDrawPrimitive ( device, type, start, count );
    afterDraw ( device );
    return result;
}

static HRESULT __stdcall hkDrawIndexed ( IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, INT baseVertex,
        UINT minVertex, UINT numVertices, UINT startIndex, UINT count )
{
    beforeDraw ( device );
    const HRESULT result = oDrawIndexed ( device, type, baseVertex, minVertex, numVertices, startIndex, count );
    afterDraw ( device );
    return result;
}

static HRESULT __stdcall hkDrawPrimitiveUP ( IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, UINT count,
        const void *data, UINT stride )
{
    beforeDraw ( device );
    const HRESULT result = oDrawPrimitiveUP ( device, type, count, data, stride );
    afterDraw ( device );
    return result;
}

static HRESULT __stdcall hkDrawIndexedUP ( IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, UINT minVertex,
        UINT numVertices, UINT count, const void *indices, D3DFORMAT indexFormat, const void *data, UINT stride )
{
    beforeDraw ( device );
    const HRESULT result = oDrawIndexedUP ( device, type, minVertex, numVertices, count, indices, indexFormat, data, stride );
    afterDraw ( device );
    return result;
}

static bool hookMethod ( void **vtable, int slot, void *detour, void **original )
{
    void *target = vtable[slot];

    if ( MH_CreateHook ( target, detour, original ) != MH_OK )
        return false;

    return ( MH_EnableHook ( target ) == MH_OK );
}

} // anonymous namespace

namespace DllRtHazard
{

void install ( IDirect3DDevice9 *device )
{
    static bool tried = false;

    if ( tried || !device )
        return;

    tried = true;

    // Take over what is bound right now, we are being installed in the middle of a running game
    memset ( boundTexture, 0, sizeof ( boundTexture ) );
    memset ( targetTexture, 0, sizeof ( targetTexture ) );
    memset ( targetSurface, 0, sizeof ( targetSurface ) );

    for ( int i = 0; i < NUM_TARGETS; ++i )
    {
        IDirect3DSurface9 *surface = 0;

        if ( SUCCEEDED ( device->GetRenderTarget ( i, &surface ) ) && surface )
        {
            targetSurface[i] = surface;
            targetTexture[i] = textureOwning ( surface );
            surface->Release();
        }
    }

    countTargetTextures();

    for ( int i = 0; i < NUM_STAGES; ++i )
    {
        IDirect3DBaseTexture9 *texture = 0;

        if ( SUCCEEDED ( device->GetTexture ( i, &texture ) ) && texture )
        {
            boundTexture[i] = texture;
            texture->Release();
        }
    }

    gameDevice = device;

    // Inline hooks on the code the methods run, not on the vtable, because the runtime rebuilds the vtable in Reset
    void **vtable = * ( void *** ) device;

    const bool ok =
        hookMethod ( vtable, VT_SET_RENDER_TARGET, ( void * ) &hkSetRenderTarget, ( void ** ) &oSetRenderTarget )
        && hookMethod ( vtable, VT_SET_TEXTURE, ( void * ) &hkSetTexture, ( void ** ) &oSetTexture )
        && hookMethod ( vtable, VT_DRAW_PRIMITIVE, ( void * ) &hkDrawPrimitive, ( void ** ) &oDrawPrimitive )
        && hookMethod ( vtable, VT_DRAW_INDEXED, ( void * ) &hkDrawIndexed, ( void ** ) &oDrawIndexed )
        && hookMethod ( vtable, VT_DRAW_PRIMITIVE_UP, ( void * ) &hkDrawPrimitiveUP, ( void ** ) &oDrawPrimitiveUP )
        && hookMethod ( vtable, VT_DRAW_INDEXED_UP, ( void * ) &hkDrawIndexedUP, ( void ** ) &oDrawIndexedUP );

    if ( !ok )
    {
        // A half installed set would track state without being able to act on it, so stop acting on anything
        LOG ( "Render target hazard hooks failed" );
        gameDevice = 0;
    }
}

void invalidate()
{
    // A reset unbinds everything, and fails while any default pool resource is alive
    releaseCopies();
    numSwaps = 0;

    memset ( boundTexture, 0, sizeof ( boundTexture ) );
    memset ( targetTexture, 0, sizeof ( targetTexture ) );
    memset ( targetSurface, 0, sizeof ( targetSurface ) );
    numTargetTextures = 0;
}

} // namespace DllRtHazard
