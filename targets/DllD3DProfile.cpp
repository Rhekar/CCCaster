#include "DllD3DProfile.hpp"
#include "DllPacingTrace.hpp"
#include "DllTestOptions.hpp"
#include "ProcessManager.hpp"
#include "Constants.hpp"
#include "Logger.hpp"

#include <windows.h>
#include <d3d9.h>
#include <MinHook.h>

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

namespace DllD3DProfile
{

namespace
{

enum Method
{
    CreateTexture, CreateVertexBuffer, CreateIndexBuffer, UpdateSurface, UpdateTexture,
    GetRenderTargetData, StretchRect, ColorFill, SetRenderTarget, SetDepthStencilSurface,
    BeginScene, EndScene, Clear, SetTransform, SetViewport, SetRenderState, SetTexture,
    SetTextureStageState, SetSamplerState, DrawPrimitive, DrawIndexedPrimitive, DrawPrimitiveUP,
    DrawIndexedPrimitiveUP, SetVertexDeclaration, SetFVF, SetVertexShader, SetVertexShaderConstantF,
    SetStreamSource, SetIndices, SetPixelShader, SetPixelShaderConstantF,
    TextureLockRect, TextureUnlockRect, SurfaceLockRect, SurfaceUnlockRect,
    VertexBufferLock, VertexBufferUnlock, IndexBufferLock, IndexBufferUnlock,
    EnterCriticalSectionCall,
    MethodCount
};

// CSV column prefixes, in Method order
const char *const methodNames[MethodCount] =
{
    "create_texture", "create_vb", "create_ib", "update_surface", "update_texture",
    "get_rt_data", "stretch_rect", "color_fill", "set_rt", "set_depth_stencil",
    "begin_scene", "end_scene", "clear", "set_transform", "set_viewport", "set_render_state", "set_texture",
    "set_tss", "set_sampler_state", "draw", "draw_indexed", "draw_up",
    "draw_indexed_up", "set_vertex_decl", "set_fvf", "set_vs", "set_vs_const",
    "set_stream_source", "set_indices", "set_ps", "set_ps_const",
    "texture_lock", "texture_unlock", "surface_lock", "surface_unlock",
    "vb_lock", "vb_unlock", "ib_lock", "ib_unlock",
    "enter_critical_section",
};

// The game's import table entry for EnterCriticalSection
uint32_t *const EnterCriticalSectionImport = ( uint32_t * ) 0x51B078;

// About 9 minutes of frames at 60 FPS, allocated only when profiling is on
const size_t capacity = 1 << 15;

struct Totals
{
    uint32_t count[MethodCount];
    uint32_t ticks[MethodCount];
};

struct Row
{
    uint32_t index, frame;
    int64_t end;
    Totals totals;
    uint32_t otherCount, otherTicks;
};

struct State
{
    std::vector<Row> rows;
    size_t flushed = 0;
    Totals current = {};
    volatile LONG otherCount = 0, otherTicks = 0;
    DWORD gameThread = 0;
    bool headerWritten = false;

    State() { rows.reserve ( capacity ); }
};

State *profile = 0;
bool installAttempted = false;

int64_t now()
{
    LARGE_INTEGER counter;
    QueryPerformanceCounter ( &counter );
    return counter.QuadPart;
}

// Draw-state log (CCCASTER_D3D_STATE_LOG=1): the states each draw uses, to find which drawing
// a missing effect depends on. Shadow copies of the tracked states are kept from the setters;
// each distinct combination at a draw gets an id, and each frame records draws per id.

const D3DRENDERSTATETYPE trackedRenderStates[] =
{
    D3DRS_ZENABLE, D3DRS_SHADEMODE, D3DRS_ZWRITEENABLE, D3DRS_ALPHATESTENABLE, D3DRS_SRCBLEND,
    D3DRS_DESTBLEND, D3DRS_CULLMODE, D3DRS_ZFUNC, D3DRS_ALPHAREF, D3DRS_ALPHAFUNC,
    D3DRS_ALPHABLENDENABLE, D3DRS_FOGENABLE, D3DRS_SPECULARENABLE, D3DRS_STENCILENABLE,
    D3DRS_TEXTUREFACTOR, D3DRS_LIGHTING, D3DRS_COLORVERTEX, D3DRS_DIFFUSEMATERIALSOURCE,
    D3DRS_COLORWRITEENABLE, D3DRS_BLENDOP, D3DRS_SRGBWRITEENABLE, D3DRS_SEPARATEALPHABLENDENABLE,
    D3DRS_SRCBLENDALPHA, D3DRS_DESTBLENDALPHA, D3DRS_BLENDOPALPHA,
};

const char *const trackedRenderStateNames[] =
{
    "zenable", "shademode", "zwrite", "alphatest", "srcblend",
    "destblend", "cull", "zfunc", "alpharef", "alphafunc",
    "alphablend", "fog", "specular", "stencil",
    "tfactor", "lighting", "colorvertex", "diffusesource",
    "colorwrite", "blendop", "srgbwrite", "sepalpha",
    "srcblendalpha", "destblendalpha", "blendopalpha",
};

const size_t renderStateCount = sizeof ( trackedRenderStates ) / sizeof ( trackedRenderStates[0] );

const D3DTEXTURESTAGESTATETYPE trackedStageStates[] =
{
    D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1,
    D3DTSS_ALPHAARG2, D3DTSS_TEXCOORDINDEX, D3DTSS_COLORARG0, D3DTSS_ALPHAARG0, D3DTSS_RESULTARG,
    D3DTSS_CONSTANT,
};

const char *const trackedStageStateNames[] =
{
    "colorop", "colorarg1", "colorarg2", "alphaop", "alphaarg1",
    "alphaarg2", "texcoord", "colorarg0", "alphaarg0", "resultarg",
    "constant",
};

const size_t stageStateCount = sizeof ( trackedStageStates ) / sizeof ( trackedStageStates[0] );
const size_t trackedStages = 3;

// The key of one draw's states. Compared with memcmp, so it holds only fixed-size integers.
struct DrawState
{
    uint32_t method, primitive, fvf, vertexShader, pixelShader;
    uint32_t hasSpecular; // an UP draw with a vertex whose specular color is not black
    uint32_t textureFormat[trackedStages], textureUsage[trackedStages];
    uint32_t renderState[renderStateCount];
    uint32_t stageState[trackedStages][stageStateCount];

    bool operator< ( const DrawState& other ) const { return std::memcmp ( this, &other, sizeof ( *this ) ) < 0; }
};

struct Combo
{
    DrawState state;
    uint32_t firstIndex, firstFrame, frames, draws;
    uint32_t sampleDiffuse;   // first vertex's diffuse color of the first UP draw, if it has one
    uint32_t sampleSpecular;  // the first non-black specular color of the first UP draw, if any
    float pixelConstants[16]; // c0-c3 at the first draw
};

struct FrameEntry
{
    uint32_t index, frame, combo, draws;
};

const size_t maxCombos = 4096;
const size_t entryCapacity = 1 << 19;

struct StateLog
{
    uint32_t renderState[256];
    uint32_t stageState[trackedStages][33];
    uint32_t fvf = 0, vertexShader = 0, pixelShader = 0;
    uint32_t textureFormat[trackedStages] = {}, textureUsage[trackedStages] = {};
    float pixelConstants[16] = {};

    // Shaders by first use: id 1 upwards, with their token streams
    std::map<void *, uint32_t> shaderIds;
    std::vector<std::vector<DWORD>> shaderTokens;

    std::map<DrawState, uint32_t> comboIds;
    std::vector<Combo> combos;
    std::map<uint32_t, uint32_t> frameDraws; // combo id -> draws this frame
    std::vector<FrameEntry> entries;
    size_t flushedEntries = 0;
    bool full = false;

    StateLog()
    {
        std::memset ( renderState, 0, sizeof ( renderState ) );
        std::memset ( stageState, 0, sizeof ( stageState ) );
        entries.reserve ( entryCapacity );
    }
};

StateLog *stateLog = 0;

void record ( Method method, int64_t ticks )
{
    if ( GetCurrentThreadId() == profile->gameThread )
    {
        ++profile->current.count[method];
        profile->current.ticks[method] += uint32_t ( ticks );
        return;
    }

    InterlockedIncrement ( &profile->otherCount );
    InterlockedExchangeAdd ( &profile->otherTicks, LONG ( ticks ) );
}

// Called before each hooked method on the game thread when the state log is on. Methods
// without a specialization are not observed.
template<Method M, typename... Args>
inline void observe ( Args... ) {}

uint32_t shaderId ( void *shader )
{
    if ( !shader )
        return 0;

    std::map<void *, uint32_t>::iterator it = stateLog->shaderIds.find ( shader );
    if ( it != stateLog->shaderIds.end() )
        return it->second;

    std::vector<DWORD> tokens;
    UINT size = 0;
    IDirect3DPixelShader9 *pixelShader = static_cast<IDirect3DPixelShader9 *> ( shader );
    if ( pixelShader->GetFunction ( 0, &size ) == D3D_OK && size )
    {
        tokens.resize ( size / sizeof ( DWORD ) );
        pixelShader->GetFunction ( &tokens[0], &size );
    }

    const uint32_t id = uint32_t ( stateLog->shaderTokens.size() + 1 );
    stateLog->shaderTokens.push_back ( tokens );
    stateLog->shaderIds[shader] = id;
    return id;
}

template<>
inline void observe<SetRenderState, D3DRENDERSTATETYPE, DWORD> ( D3DRENDERSTATETYPE state, DWORD value )
{
    if ( uint32_t ( state ) < 256 )
        stateLog->renderState[state] = value;
}

template<>
inline void observe<SetTextureStageState, DWORD, D3DTEXTURESTAGESTATETYPE, DWORD> ( DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value )
{
    if ( stage < trackedStages && uint32_t ( type ) < 33 )
        stateLog->stageState[stage][type] = value;
}

template<>
inline void observe<SetTexture, DWORD, IDirect3DBaseTexture9 *> ( DWORD stage, IDirect3DBaseTexture9 *texture )
{
    if ( stage >= trackedStages )
        return;

    // 0 for no texture, 1 for a texture that is not 2D, otherwise the 2D texture's format
    uint32_t format = 0, usage = 0;
    if ( texture )
    {
        format = 1;
        D3DSURFACE_DESC desc;
        if ( texture->GetType() == D3DRTYPE_TEXTURE
                && static_cast<IDirect3DTexture9 *> ( texture )->GetLevelDesc ( 0, &desc ) == D3D_OK )
        {
            format = desc.Format;
            usage = desc.Usage;
        }
    }

    stateLog->textureFormat[stage] = format;
    stateLog->textureUsage[stage] = usage;
}

template<>
inline void observe<SetFVF, DWORD> ( DWORD fvf )
{
    stateLog->fvf = fvf;
}

template<>
inline void observe<SetVertexShader, IDirect3DVertexShader9 *> ( IDirect3DVertexShader9 *shader )
{
    stateLog->vertexShader = shader ? 1 : 0;
}

template<>
inline void observe<SetPixelShader, IDirect3DPixelShader9 *> ( IDirect3DPixelShader9 *shader )
{
    stateLog->pixelShader = shaderId ( shader );
}

template<>
inline void observe<SetPixelShaderConstantF, UINT, const float *, UINT> ( UINT start, const float *data, UINT count )
{
    for ( UINT i = 0; i < count; ++i )
        if ( start + i < 4 )
            std::memcpy ( &stateLog->pixelConstants[ ( start + i ) * 4], &data[i * 4], 4 * sizeof ( float ) );
}

// Byte offset of the diffuse color in a vertex of this FVF, or -1 if it has none
int diffuseOffset ( DWORD fvf )
{
    if ( !( fvf & D3DFVF_DIFFUSE ) )
        return -1;

    int offset = 0;
    switch ( fvf & D3DFVF_POSITION_MASK )
    {
        case D3DFVF_XYZ: offset = 12; break;
        case D3DFVF_XYZRHW: offset = 16; break;
        case D3DFVF_XYZW: offset = 16; break;
        case D3DFVF_XYZB1: offset = 16; break;
        case D3DFVF_XYZB2: offset = 20; break;
        case D3DFVF_XYZB3: offset = 24; break;
        case D3DFVF_XYZB4: offset = 28; break;
        case D3DFVF_XYZB5: offset = 32; break;
        default: return -1;
    }
    if ( fvf & D3DFVF_NORMAL )
        offset += 12;
    if ( fvf & D3DFVF_PSIZE )
        offset += 4;
    return offset;
}

// Vertices a non-indexed draw of this many primitives uses
UINT vertexCount ( D3DPRIMITIVETYPE type, UINT primitives )
{
    switch ( type )
    {
        case D3DPT_POINTLIST: return primitives;
        case D3DPT_LINELIST: return primitives * 2;
        case D3DPT_LINESTRIP: return primitives + 1;
        case D3DPT_TRIANGLELIST: return primitives * 3;
        case D3DPT_TRIANGLESTRIP:
        case D3DPT_TRIANGLEFAN: return primitives + 2;
        default: return 0;
    }
}

// The first non-black specular color among the vertices, or 0
uint32_t findSpecular ( const void *vertices, UINT first, UINT count, UINT stride )
{
    const int diffuse = diffuseOffset ( stateLog->fvf );
    if ( !vertices || stateLog->vertexShader || !( stateLog->fvf & D3DFVF_SPECULAR ) || diffuse < 0 )
        return 0;

    const char *data = static_cast<const char *> ( vertices ) + diffuse + 4;
    for ( UINT i = first; i < first + count; ++i )
    {
        uint32_t specular;
        std::memcpy ( &specular, data + i * stride, sizeof ( specular ) );
        if ( specular & 0xFFFFFF )
            return specular;
    }
    return 0;
}

void recordDraw ( Method method, uint32_t primitive, const void *vertices, uint32_t specular )
{
    DrawState key;
    std::memset ( &key, 0, sizeof ( key ) );
    key.method = method;
    key.primitive = primitive;
    key.fvf = stateLog->fvf;
    key.vertexShader = stateLog->vertexShader;
    key.pixelShader = stateLog->pixelShader;
    key.hasSpecular = specular ? 1 : 0;
    for ( size_t stage = 0; stage < trackedStages; ++stage )
    {
        key.textureFormat[stage] = stateLog->textureFormat[stage];
        key.textureUsage[stage] = stateLog->textureUsage[stage];
        for ( size_t i = 0; i < stageStateCount; ++i )
            key.stageState[stage][i] = stateLog->stageState[stage][trackedStageStates[i]];
    }
    for ( size_t i = 0; i < renderStateCount; ++i )
        key.renderState[i] = stateLog->renderState[trackedRenderStates[i]];

    uint32_t id;
    std::map<DrawState, uint32_t>::iterator it = stateLog->comboIds.find ( key );
    if ( it != stateLog->comboIds.end() )
    {
        id = it->second;
    }
    else
    {
        if ( stateLog->combos.size() >= maxCombos )
            return;

        Combo combo;
        std::memset ( &combo, 0, sizeof ( combo ) );
        combo.state = key;
        PacingTrace::currentFrame ( combo.firstIndex, combo.firstFrame );
        std::memcpy ( combo.pixelConstants, stateLog->pixelConstants, sizeof ( combo.pixelConstants ) );
        combo.sampleSpecular = specular;

        const int offset = diffuseOffset ( stateLog->fvf );
        if ( vertices && offset >= 0 && !stateLog->vertexShader )
            std::memcpy ( &combo.sampleDiffuse, static_cast<const char *> ( vertices ) + offset, sizeof ( uint32_t ) );

        id = uint32_t ( stateLog->combos.size() );
        stateLog->combos.push_back ( combo );
        stateLog->comboIds[key] = id;
    }

    ++stateLog->combos[id].draws;
    ++stateLog->frameDraws[id];
}

template<>
inline void observe<DrawPrimitive, D3DPRIMITIVETYPE, UINT, UINT> ( D3DPRIMITIVETYPE type, UINT, UINT )
{
    recordDraw ( DrawPrimitive, type, 0, 0 );
}

template<>
inline void observe<DrawIndexedPrimitive, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT> ( D3DPRIMITIVETYPE type, INT, UINT, UINT, UINT, UINT )
{
    recordDraw ( DrawIndexedPrimitive, type, 0, 0 );
}

template<>
inline void observe<DrawPrimitiveUP, D3DPRIMITIVETYPE, UINT, const void *, UINT> ( D3DPRIMITIVETYPE type, UINT primitives, const void *vertices, UINT stride )
{
    recordDraw ( DrawPrimitiveUP, type, vertices, findSpecular ( vertices, 0, vertexCount ( type, primitives ), stride ) );
}

template<>
inline void observe<DrawIndexedPrimitiveUP, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT> (
    D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT, const void *, D3DFORMAT, const void *vertices, UINT stride )
{
    recordDraw ( DrawIndexedPrimitiveUP, type, vertices, findSpecular ( vertices, minIndex, vertexCount, stride ) );
}

// Starts the shadow states from the device's current values
void initStateLog ( IDirect3DDevice9 *device )
{
    stateLog = new StateLog();

    for ( size_t i = 0; i < renderStateCount; ++i )
    {
        DWORD value = 0;
        device->GetRenderState ( trackedRenderStates[i], &value );
        stateLog->renderState[trackedRenderStates[i]] = value;
    }

    for ( size_t stage = 0; stage < trackedStages; ++stage )
        for ( size_t i = 0; i < stageStateCount; ++i )
        {
            DWORD value = 0;
            device->GetTextureStageState ( stage, trackedStageStates[i], &value );
            stateLog->stageState[stage][trackedStageStates[i]] = value;
        }

    DWORD fvf = 0;
    device->GetFVF ( &fvf );
    stateLog->fvf = fvf;
}

// Times one COM method; Args are the method's parameters after the object pointer
template<Method M, typename... Args>
struct Detour
{
    typedef HRESULT ( STDMETHODCALLTYPE *Fn ) ( void *, Args... );
    static Fn original;

    static HRESULT STDMETHODCALLTYPE call ( void *object, Args... args )
    {
        if ( stateLog && GetCurrentThreadId() == profile->gameThread )
            observe<M, Args...> ( args... );

        const int64_t start = now();
        const HRESULT result = original ( object, args... );
        record ( M, now() - start );
        return result;
    }
};

template<Method M, typename... Args>
typename Detour<M, Args...>::Fn Detour<M, Args...>::original = 0;

template<Method M, typename... Args>
void hookSlot ( void *object, size_t slot )
{
    void *target = ( *reinterpret_cast<void ***> ( object ) ) [slot];
    MH_STATUS status = MH_CreateHook ( target, ( void * ) &Detour<M, Args...>::call,
                                       ( void ** ) &Detour<M, Args...>::original );
    if ( status == MH_OK )
        status = MH_EnableHook ( target );

    if ( status != MH_OK )
        LOG ( "d3d profile: hooking %s failed: %s", methodNames[M], MH_StatusString ( status ) );
}

typedef void ( WINAPI *EnterCriticalSectionFn ) ( LPCRITICAL_SECTION );
EnterCriticalSectionFn originalEnterCriticalSection = 0;

void WINAPI enterCriticalSection ( LPCRITICAL_SECTION section )
{
    const int64_t start = now();
    originalEnterCriticalSection ( section );
    record ( EnterCriticalSectionCall, now() - start );
}

void hookImport ( uint32_t *entry, void *detour, void **original )
{
    DWORD protection;
    VirtualProtect ( entry, sizeof ( *entry ), PAGE_READWRITE, &protection );
    *original = ( void * ) *entry;
    *entry = ( uint32_t ) detour;
    VirtualProtect ( entry, sizeof ( *entry ), protection, &protection );
}

void install ( IDirect3DDevice9 *device )
{
    // One object of each other interface, to reach its shared method table
    IDirect3DSurface9 *surface = 0;
    IDirect3DTexture9 *texture = 0;
    IDirect3DVertexBuffer9 *vertexBuffer = 0;
    IDirect3DIndexBuffer9 *indexBuffer = 0;

    device->GetBackBuffer ( 0, 0, D3DBACKBUFFER_TYPE_MONO, &surface );
    device->CreateTexture ( 1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, 0 );
    device->CreateVertexBuffer ( 16, 0, 0, D3DPOOL_MANAGED, &vertexBuffer, 0 );
    device->CreateIndexBuffer ( 16, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &indexBuffer, 0 );

    const MH_STATUS status = MH_Initialize();
    if ( status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED )
    {
        LOG ( "d3d profile: MinHook initialize failed: %s", MH_StatusString ( status ) );
        return;
    }

    // Slots counted from d3d9.h. CreatePixelShader (106) is left to the lrp fix.
    hookSlot<CreateTexture, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9 **, HANDLE *> ( device, 23 );
    hookSlot<CreateVertexBuffer, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9 **, HANDLE *> ( device, 26 );
    hookSlot<CreateIndexBuffer, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9 **, HANDLE *> ( device, 27 );
    hookSlot<UpdateSurface, IDirect3DSurface9 *, const RECT *, IDirect3DSurface9 *, const POINT *> ( device, 30 );
    hookSlot<UpdateTexture, IDirect3DBaseTexture9 *, IDirect3DBaseTexture9 *> ( device, 31 );
    hookSlot<GetRenderTargetData, IDirect3DSurface9 *, IDirect3DSurface9 *> ( device, 32 );
    hookSlot<StretchRect, IDirect3DSurface9 *, const RECT *, IDirect3DSurface9 *, const RECT *, D3DTEXTUREFILTERTYPE> ( device, 34 );
    hookSlot<ColorFill, IDirect3DSurface9 *, const RECT *, D3DCOLOR> ( device, 35 );
    hookSlot<SetRenderTarget, DWORD, IDirect3DSurface9 *> ( device, 37 );
    hookSlot<SetDepthStencilSurface, IDirect3DSurface9 *> ( device, 39 );
    hookSlot<BeginScene> ( device, 41 );
    hookSlot<EndScene> ( device, 42 );
    hookSlot<Clear, DWORD, const D3DRECT *, DWORD, D3DCOLOR, float, DWORD> ( device, 43 );
    hookSlot<SetTransform, D3DTRANSFORMSTATETYPE, const D3DMATRIX *> ( device, 44 );
    hookSlot<SetViewport, const D3DVIEWPORT9 *> ( device, 47 );
    hookSlot<SetRenderState, D3DRENDERSTATETYPE, DWORD> ( device, 57 );
    hookSlot<SetTexture, DWORD, IDirect3DBaseTexture9 *> ( device, 65 );
    hookSlot<SetTextureStageState, DWORD, D3DTEXTURESTAGESTATETYPE, DWORD> ( device, 67 );
    hookSlot<SetSamplerState, DWORD, D3DSAMPLERSTATETYPE, DWORD> ( device, 69 );
    hookSlot<DrawPrimitive, D3DPRIMITIVETYPE, UINT, UINT> ( device, 81 );
    hookSlot<DrawIndexedPrimitive, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT> ( device, 82 );
    hookSlot<DrawPrimitiveUP, D3DPRIMITIVETYPE, UINT, const void *, UINT> ( device, 83 );
    hookSlot<DrawIndexedPrimitiveUP, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void *, D3DFORMAT, const void *, UINT> ( device, 84 );
    hookSlot<SetVertexDeclaration, IDirect3DVertexDeclaration9 *> ( device, 87 );
    hookSlot<SetFVF, DWORD> ( device, 89 );
    hookSlot<SetVertexShader, IDirect3DVertexShader9 *> ( device, 92 );
    hookSlot<SetVertexShaderConstantF, UINT, const float *, UINT> ( device, 94 );
    hookSlot<SetStreamSource, UINT, IDirect3DVertexBuffer9 *, UINT, UINT> ( device, 100 );
    hookSlot<SetIndices, IDirect3DIndexBuffer9 *> ( device, 104 );
    hookSlot<SetPixelShader, IDirect3DPixelShader9 *> ( device, 107 );
    hookSlot<SetPixelShaderConstantF, UINT, const float *, UINT> ( device, 109 );

    if ( texture )
    {
        hookSlot<TextureLockRect, UINT, D3DLOCKED_RECT *, const RECT *, DWORD> ( texture, 19 );
        hookSlot<TextureUnlockRect, UINT> ( texture, 20 );
        texture->Release();
    }

    if ( surface )
    {
        hookSlot<SurfaceLockRect, D3DLOCKED_RECT *, const RECT *, DWORD> ( surface, 13 );
        hookSlot<SurfaceUnlockRect> ( surface, 14 );
        surface->Release();
    }

    if ( vertexBuffer )
    {
        hookSlot<VertexBufferLock, UINT, UINT, void **, DWORD> ( vertexBuffer, 11 );
        hookSlot<VertexBufferUnlock> ( vertexBuffer, 12 );
        vertexBuffer->Release();
    }

    if ( indexBuffer )
    {
        hookSlot<IndexBufferLock, UINT, UINT, void **, DWORD> ( indexBuffer, 11 );
        hookSlot<IndexBufferUnlock> ( indexBuffer, 12 );
        indexBuffer->Release();
    }

    hookImport ( EnterCriticalSectionImport, ( void * ) enterCriticalSection, ( void ** ) &originalEnterCriticalSection );

    LOG ( "d3d profile: installed" );
}

} // namespace

void frameEnd()
{
    if ( !installAttempted )
    {
        installAttempted = true;

        IDirect3DDevice9 *device = *reinterpret_cast<IDirect3DDevice9 **> ( CC_D3DX9_OBJ_ADDR );
        const bool logStates = diagnosticOptionEnabled ( "CCCASTER_D3D_STATE_LOG", false );
        if ( ! ( diagnosticOptionEnabled ( "CCCASTER_D3D_PROFILE", false ) || logStates ) || !ProcessManager::isWine() || !device )
            return;

        profile = new State();
        profile->gameThread = GetCurrentThreadId();
        if ( logStates )
            initStateLog ( device );
        install ( device );
        return;
    }

    if ( !profile || profile->rows.size() >= capacity )
        return;

    Row row;
    row.index = 0;
    row.frame = 0;
    PacingTrace::currentFrame ( row.index, row.frame );
    row.end = now();
    row.totals = profile->current;
    row.otherCount = uint32_t ( InterlockedExchange ( &profile->otherCount, 0 ) );
    row.otherTicks = uint32_t ( InterlockedExchange ( &profile->otherTicks, 0 ) );
    profile->rows.push_back ( row );
    profile->current = Totals();

    if ( !stateLog )
        return;

    for ( std::map<uint32_t, uint32_t>::const_iterator it = stateLog->frameDraws.begin(); it != stateLog->frameDraws.end(); ++it )
    {
        ++stateLog->combos[it->first].frames;
        if ( stateLog->entries.size() < entryCapacity )
        {
            FrameEntry entry = { row.index, row.frame, it->first, it->second };
            stateLog->entries.push_back ( entry );
        }
    }
    stateLog->frameDraws.clear();
}

namespace
{

// Rewrites the combination and shader tables, and appends the new per-frame entries
void flushStateLog ( const std::string& folder )
{
    if ( FILE *file = std::fopen ( ( folder + "d3d_state_combos.csv" ).c_str(), "w" ) )
    {
        std::fprintf ( file, "id,first_index,first_frame,frames,draws,method,primitive,fvf,vs,ps,has_specular" );
        for ( size_t stage = 0; stage < trackedStages; ++stage )
            std::fprintf ( file, ",tex%u_format,tex%u_usage", unsigned ( stage ), unsigned ( stage ) );
        for ( size_t i = 0; i < renderStateCount; ++i )
            std::fprintf ( file, ",%s", trackedRenderStateNames[i] );
        for ( size_t stage = 0; stage < trackedStages; ++stage )
            for ( size_t i = 0; i < stageStateCount; ++i )
                std::fprintf ( file, ",s%u_%s", unsigned ( stage ), trackedStageStateNames[i] );
        std::fprintf ( file, ",sample_diffuse,sample_specular" );
        for ( size_t i = 0; i < 16; ++i )
            std::fprintf ( file, ",c%u_%c", unsigned ( i / 4 ), "xyzw"[i % 4] );
        std::fprintf ( file, "\n" );

        for ( size_t id = 0; id < stateLog->combos.size(); ++id )
        {
            const Combo& c = stateLog->combos[id];
            const DrawState& k = c.state;
            std::fprintf ( file, "%u,%u,%u,%u,%u,%s,%u,0x%x,%u,%u,%u", unsigned ( id ), c.firstIndex, c.firstFrame, c.frames, c.draws,
                           methodNames[k.method], k.primitive, k.fvf, k.vertexShader, k.pixelShader, k.hasSpecular );
            for ( size_t stage = 0; stage < trackedStages; ++stage )
                std::fprintf ( file, ",%u,0x%x", k.textureFormat[stage], k.textureUsage[stage] );
            for ( size_t i = 0; i < renderStateCount; ++i )
                std::fprintf ( file, ",0x%x", k.renderState[i] );
            for ( size_t stage = 0; stage < trackedStages; ++stage )
                for ( size_t i = 0; i < stageStateCount; ++i )
                    std::fprintf ( file, ",0x%x", k.stageState[stage][i] );
            std::fprintf ( file, ",0x%08x,0x%08x", c.sampleDiffuse, c.sampleSpecular );
            for ( size_t i = 0; i < 16; ++i )
                std::fprintf ( file, ",%g", c.pixelConstants[i] );
            std::fprintf ( file, "\n" );
        }
        std::fclose ( file );
    }

    if ( FILE *file = std::fopen ( ( folder + "d3d_pixel_shaders.txt" ).c_str(), "w" ) )
    {
        for ( size_t id = 0; id < stateLog->shaderTokens.size(); ++id )
        {
            std::fprintf ( file, "ps %u:", unsigned ( id + 1 ) );
            for ( DWORD token : stateLog->shaderTokens[id] )
                std::fprintf ( file, " %08lx", ( unsigned long ) token );
            std::fprintf ( file, "\n" );
        }
        std::fclose ( file );
    }

    if ( stateLog->flushedEntries >= stateLog->entries.size() )
        return;

    if ( FILE *file = std::fopen ( ( folder + "d3d_state_frames.csv" ).c_str(), "a" ) )
    {
        if ( stateLog->flushedEntries == 0 )
            std::fprintf ( file, "# session\nindex,frame,combo,draws\n" );
        for ( size_t i = stateLog->flushedEntries; i < stateLog->entries.size(); ++i )
        {
            const FrameEntry& e = stateLog->entries[i];
            std::fprintf ( file, "%u,%u,%u,%u\n", e.index, e.frame, e.combo, e.draws );
        }
        std::fclose ( file );
        stateLog->flushedEntries = stateLog->entries.size();
    }
}

} // namespace

void flush ( const std::string& path )
{
    if ( !profile || profile->flushed >= profile->rows.size() )
        return;

    FILE *file = std::fopen ( path.c_str(), "a" );
    if ( !file )
        return;

    if ( !profile->headerWritten )
    {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency ( &frequency );
        std::fprintf ( file, "# session qpc_frequency=%lld\nindex,frame,end", ( long long ) frequency.QuadPart );
        for ( size_t m = 0; m < MethodCount; ++m )
            std::fprintf ( file, ",%s_n,%s_ticks", methodNames[m], methodNames[m] );
        std::fprintf ( file, ",other_thread_n,other_thread_ticks\n" );
        profile->headerWritten = true;
    }

    for ( size_t i = profile->flushed; i < profile->rows.size(); ++i )
    {
        const Row& r = profile->rows[i];
        std::fprintf ( file, "%u,%u,%lld", r.index, r.frame, ( long long ) r.end );
        for ( size_t m = 0; m < MethodCount; ++m )
            std::fprintf ( file, ",%u,%u", r.totals.count[m], r.totals.ticks[m] );
        std::fprintf ( file, ",%u,%u\n", r.otherCount, r.otherTicks );
    }

    std::fclose ( file );
    profile->flushed = profile->rows.size();

    if ( stateLog )
        flushStateLog ( path.substr ( 0, path.find_last_of ( "/\\" ) + 1 ) );
}

} // namespace DllD3DProfile
