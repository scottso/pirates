// Tests of d3d9metal's state blocks, through the device itself: the one use the game makes of them is the screen flash
// (src/render/TimedEffects.cpp, DrawScreenFlashOverlay: CreateStateBlock(D3DSBT_ALL), change a lot of state, draw two
// quads, Apply). Checks that Apply restores everything the device reports (render states, stage and sampler states,
// transforms, material, lights, viewport, scissor, constants, streams, indices, declaration, FVF, shaders, textures), that
// the references the block and the device hold balance, and that the next draw uses the restored state. Needs a GPU and
// the Metal build of the renderer (build with --target statecheck; run from the build directory):
//
//   statecheck
#include <SDL3/SDL.h>
#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#undef printf

extern "C" IDirect3D9* Direct3DCreate9(UINT sdkVersion);

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failures; \
            std::printf("  FAIL: " __VA_ARGS__); \
            std::printf("\n"); \
        } \
    } while (0)

static const int EDGE = 64;
static const int STAGES = 8, SAMPLERS = 16, STREAMS = 16;
static IDirect3DDevice9* g_device;
static IDirect3DSurface9* g_readback;

struct Vertex {
    float x, y, z, rhw;
    DWORD color;
};

static void Quad(DWORD color) {
    Vertex v[4] = {{-0.5f, -0.5f, 0.5f, 1, color},
                   {EDGE - 0.5f, -0.5f, 0.5f, 1, color},
                   {-0.5f, EDGE - 0.5f, 0.5f, 1, color},
                   {EDGE - 0.5f, EDGE - 0.5f, 0.5f, 1, color}};
    g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    g_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex));
}

static DWORD Pixel(int x, int y) {
    IDirect3DSurface9* target = nullptr;
    g_device->GetRenderTarget(0, &target);
    g_device->GetRenderTargetData(target, g_readback);
    target->Release();
    D3DLOCKED_RECT locked;
    g_readback->LockRect(&locked, nullptr, D3DLOCK_READONLY);
    DWORD value = ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x] & 0xffffff;
    g_readback->UnlockRect();
    return value;
}

static bool Near(DWORD a, DWORD b, int tolerance = 1) {
    for (int shift = 0; shift < 24; shift += 8) {
        int d = (int)((a >> shift) & 0xff) - (int)((b >> shift) & 0xff);
        if (d > tolerance || d < -tolerance) {
            return false;
        }
    }
    return true;
}

// The reference count of an object, probed (the pointer is not released).
static ULONG Refs(IUnknown* object) {
    object->AddRef();
    return object->Release();
}

// Everything the device reports about its state, as plain values (object pointers are not held).
struct Snapshot {
    std::vector<DWORD> words;
    void Add(DWORD value) { words.push_back(value); }
    void AddBytes(const void* data, size_t size) {
        const DWORD* p = (const DWORD*)data;
        for (size_t i = 0; i < size / 4; i++) {
            words.push_back(p[i]);
        }
    }
    void AddPointer(void* pointer) {
        Add((DWORD)(uintptr_t)pointer);
        Add((DWORD)((uintptr_t)pointer >> 32));
    }
};

static Snapshot Take() {
    IDirect3DDevice9* d = g_device;
    Snapshot s;
    for (UINT i = 0; i < 256; i++) {
        DWORD v = 0;
        s.Add(SUCCEEDED(d->GetRenderState((D3DRENDERSTATETYPE)i, &v)) ? v : 0xdeadbeef);
    }
    for (UINT stage = 0; stage < STAGES; stage++) {
        for (UINT type = 1; type < 33; type++) {
            DWORD v = 0;
            s.Add(SUCCEEDED(d->GetTextureStageState(stage, (D3DTEXTURESTAGESTATETYPE)type, &v)) ? v : 0xdeadbeef);
        }
    }
    for (UINT sampler = 0; sampler < SAMPLERS; sampler++) {
        for (UINT type = 1; type < 14; type++) {
            DWORD v = 0;
            s.Add(SUCCEEDED(d->GetSamplerState(sampler, (D3DSAMPLERSTATETYPE)type, &v)) ? v : 0xdeadbeef);
        }
        IDirect3DBaseTexture9* texture = nullptr;
        d->GetTexture(sampler, &texture);
        s.AddPointer(texture);
        if (texture != nullptr) {
            texture->Release();
        }
    }
    D3DTRANSFORMSTATETYPE transforms[] = {D3DTS_VIEW, D3DTS_PROJECTION, D3DTS_TEXTURE0, D3DTS_TEXTURE3, D3DTS_WORLD,
                                          (D3DTRANSFORMSTATETYPE)D3DTS_WORLDMATRIX(1)};
    for (D3DTRANSFORMSTATETYPE t : transforms) {
        D3DMATRIX m;
        d->GetTransform(t, &m);
        s.AddBytes(&m, sizeof(m));
    }
    D3DMATERIAL9 material;
    d->GetMaterial(&material);
    s.AddBytes(&material, sizeof(material));
    for (DWORD index : {0u, 1u, 40u, 482u}) {
        D3DLIGHT9 light;
        BOOL enabled = FALSE;
        HRESULT hr = d->GetLight(index, &light);
        s.Add(hr);
        if (SUCCEEDED(hr)) {
            s.AddBytes(&light, sizeof(light));
            d->GetLightEnable(index, &enabled);
        }
        s.Add(enabled);
    }
    D3DVIEWPORT9 viewport;
    d->GetViewport(&viewport);
    s.AddBytes(&viewport, sizeof(viewport));
    RECT scissor;
    d->GetScissorRect(&scissor);
    s.AddBytes(&scissor, sizeof(scissor));
    float constants[256 * 4];
    d->GetVertexShaderConstantF(0, constants, 256);
    s.AddBytes(constants, sizeof(constants));
    d->GetPixelShaderConstantF(0, constants, 8);
    s.AddBytes(constants, 8 * 4 * sizeof(float));
    for (UINT stream = 0; stream < STREAMS; stream++) {
        IDirect3DVertexBuffer9* buffer = nullptr;
        UINT offset = 0, stride = 0;
        d->GetStreamSource(stream, &buffer, &offset, &stride);
        s.AddPointer(buffer);
        s.Add(offset);
        s.Add(stride);
        if (buffer != nullptr) {
            buffer->Release();
        }
    }
    IDirect3DIndexBuffer9* indices = nullptr;
    d->GetIndices(&indices);
    s.AddPointer(indices);
    if (indices != nullptr) {
        indices->Release();
    }
    IDirect3DVertexDeclaration9* declaration = nullptr;
    d->GetVertexDeclaration(&declaration);
    s.AddPointer(declaration);
    if (declaration != nullptr) {
        declaration->Release();
    }
    DWORD fvf = 0;
    d->GetFVF(&fvf);
    s.Add(fvf);
    IDirect3DVertexShader9* vs = nullptr;
    d->GetVertexShader(&vs);
    s.AddPointer(vs);
    if (vs != nullptr) {
        vs->Release();
    }
    IDirect3DPixelShader9* ps = nullptr;
    d->GetPixelShader(&ps);
    s.AddPointer(ps);
    if (ps != nullptr) {
        ps->Release();
    }
    return s;
}

static size_t FirstDifference(const Snapshot& a, const Snapshot& b) {
    if (a.words.size() != b.words.size()) {
        return 0;
    }
    for (size_t i = 0; i < a.words.size(); i++) {
        if (a.words[i] != b.words[i]) {
            return i;
        }
    }
    return (size_t)-1;
}

static const DWORD BACK = 0x00203040;

struct Objects {
    IDirect3DTexture9* tex[3] = {};
    IDirect3DVertexBuffer9* vb = nullptr;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
};

// The state the screen flash finds: fixed function, opaque, and a set of non-default values everywhere.
static void SetPreFlashState(const Objects& o) {
    IDirect3DDevice9* d = g_device;
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_CCW);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGCOLOR, 0x00123456);
    d->SetRenderState(D3DRS_AMBIENT, 0x00654321);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
    d->SetRenderState(D3DRS_STENCILREF, 7);
    d->SetRenderState(D3DRS_STENCILMASK, 0x0f);
    d->SetRenderState(D3DRS_TEXTUREFACTOR, 0x80ff8040);
    d->SetRenderState(D3DRS_NORMALIZENORMALS, TRUE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 1);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
    d->SetTextureStageState(2, D3DTSS_BUMPENVMAT00, 0x3f000000);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_MIRROR);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    d->SetSamplerState(1, D3DSAMP_BORDERCOLOR, 0x11223344);
    d->SetSamplerState(3, D3DSAMP_MAXANISOTROPY, 4);
    d->SetTexture(0, o.tex[0]);
    d->SetTexture(2, o.tex[1]);
    D3DMATRIX m = {};
    m._11 = 2; m._22 = 3; m._33 = 4; m._44 = 1; m._41 = 5;
    d->SetTransform(D3DTS_VIEW, &m);
    d->SetTransform(D3DTS_WORLD, &m);
    m._12 = 0.5f;
    d->SetTransform(D3DTS_PROJECTION, &m);
    d->SetTransform(D3DTS_TEXTURE3, &m);
    d->SetTransform((D3DTRANSFORMSTATETYPE)D3DTS_WORLDMATRIX(1), &m);
    D3DMATERIAL9 material = {};
    material.Diffuse = {0.25f, 0.5f, 0.75f, 1.0f};
    material.Power = 8.0f;
    d->SetMaterial(&material);
    D3DLIGHT9 light = {};
    light.Type = D3DLIGHT_POINT;
    light.Diffuse = {1, 0.5f, 0.25f, 1};
    light.Position = {1, 2, 3};
    light.Range = 100;
    light.Attenuation0 = 1;
    d->SetLight(1, &light);
    d->LightEnable(1, TRUE);
    light.Position = {4, 5, 6};
    d->SetLight(40, &light);
    d->LightEnable(40, FALSE);
    light.Type = D3DLIGHT_DIRECTIONAL;
    light.Direction = {0, 0, 1};
    d->SetLight(482, &light);
    d->LightEnable(482, TRUE);
    D3DVIEWPORT9 viewport = {3, 5, 40, 30, 0.1f, 0.9f};
    d->SetViewport(&viewport);
    RECT scissor = {2, 3, 30, 31};
    d->SetScissorRect(&scissor);
    float c[4] = {1, 2, 3, 4};
    d->SetVertexShaderConstantF(0, c, 1);
    d->SetVertexShaderConstantF(255, c, 1);
    c[0] = 9;
    d->SetPixelShaderConstantF(3, c, 1);
    d->SetStreamSource(0, o.vb, 8, sizeof(Vertex));
    d->SetIndices(o.ib);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2);  // (SetFVF and SetVertexDeclaration replace each other)
    d->SetVertexDeclaration(o.decl);
    d->SetVertexShader(o.vs);
    d->SetPixelShader(o.ps);
}

// What DrawScreenFlashOverlay does between CreateStateBlock and Apply: other textures, shaders off, blending, a full
// viewport, a draw (the overlay) and then more state changes.
static void FlashLikeChanges(const Objects& o) {
    IDirect3DDevice9* d = g_device;
    D3DVIEWPORT9 viewport = {0, 0, EDGE, EDGE, 0.0f, 1.0f};
    d->SetViewport(&viewport);
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetVertexDeclaration(nullptr);
    d->SetStreamSource(0, nullptr, 0, 0);
    d->SetIndices(nullptr);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGCOLOR, 0);
    d->SetRenderState(D3DRS_AMBIENT, 0);
    d->SetRenderState(D3DRS_STENCILREF, 0);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetTextureStageState(1, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(2, D3DTSS_BUMPENVMAT00, 0);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(1, D3DSAMP_BORDERCOLOR, 0);
    d->SetTexture(0, o.tex[2]);
    d->SetTexture(2, nullptr);
    D3DMATRIX identity = {};
    identity._11 = identity._22 = identity._33 = identity._44 = 1;
    d->SetTransform(D3DTS_VIEW, &identity);
    d->SetTransform(D3DTS_WORLD, &identity);
    d->SetTransform(D3DTS_PROJECTION, &identity);
    d->SetTransform(D3DTS_TEXTURE3, &identity);
    d->SetTransform((D3DTRANSFORMSTATETYPE)D3DTS_WORLDMATRIX(1), &identity);
    D3DMATERIAL9 material = {};
    d->SetMaterial(&material);
    d->LightEnable(1, FALSE);
    d->LightEnable(40, TRUE);
    d->LightEnable(482, FALSE);
    D3DLIGHT9 light = {};
    light.Type = D3DLIGHT_DIRECTIONAL;
    light.Direction = {1, 0, 0};
    d->SetLight(1, &light);
    d->SetLight(7, &light);
    float c[4] = {0, 0, 0, 0};
    d->SetVertexShaderConstantF(0, c, 1);
    d->SetVertexShaderConstantF(255, c, 1);
    d->SetPixelShaderConstantF(3, c, 1);
}

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_Window* window = SDL_CreateWindow("statecheck", EDGE, EDGE, SDL_WINDOW_METAL | SDL_WINDOW_HIDDEN);
    if (window == nullptr) {
        std::printf("SDL_CreateWindow: %s\n", SDL_GetError());
        return 2;
    }
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp = {};
    pp.BackBufferWidth = pp.BackBufferHeight = EDGE;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.Windowed = TRUE;
    pp.hDeviceWindow = (HWND)window;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    HRESULT hr = d3d->CreateDevice(0, D3DDEVTYPE_HAL, (HWND)window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &g_device);
    if (FAILED(hr)) {
        std::printf("CreateDevice: %08x\n", (unsigned)hr);
        return 2;
    }
    IDirect3DDevice9* d = g_device;
    d->CreateOffscreenPlainSurface(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g_readback, nullptr);

    Objects o;
    for (auto& t : o.tex) {
        d->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr);
    }
    d->CreateVertexBuffer(256, 0, 0, D3DPOOL_MANAGED, &o.vb, nullptr);
    d->CreateIndexBuffer(64, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &o.ib, nullptr);
    D3DVERTEXELEMENT9 elements[] = {{0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITIONT, 0},
                                    {0, 16, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
                                    D3DDECL_END()};
    d->CreateVertexDeclaration(elements, &o.decl);
    // vs_1_1: mov oPos, v0.  ps_1_1: mov r0, v0.
    static const DWORD vsCode[] = {0xfffe0101, 0x00000001, 0xc00f0000, 0x90e40000, 0x0000ffff};
    static const DWORD psCode[] = {0xffff0101, 0x00000001, 0x800f0000, 0x90e40000, 0x0000ffff};
    d->CreateVertexShader(vsCode, &o.vs);
    d->CreatePixelShader(psCode, &o.ps);
    CHECK(o.tex[0] && o.tex[1] && o.tex[2] && o.vb && o.ib && o.decl && o.vs && o.ps, "objects created");

    IUnknown* objects[] = {o.tex[0], o.tex[1], o.tex[2], o.vb, o.ib, o.decl, o.vs, o.ps};
    const char* names[] = {"tex0", "tex1", "tex2", "vb", "ib", "decl", "vs", "ps"};
    ULONG base[8];
    for (int i = 0; i < 8; i++) {
        base[i] = Refs(objects[i]);
    }

    SetPreFlashState(o);
    ULONG held[8];  // what the device's state holds, on top of base
    for (int i = 0; i < 8; i++) {
        held[i] = Refs(objects[i]);
    }
    CHECK(held[0] == base[0] + 1 && held[1] == base[1] + 1 && held[2] == base[2] && held[3] == base[3] + 1 &&
              held[4] == base[4] + 1 && held[5] == base[5] + 1 && held[6] == base[6] + 1 && held[7] == base[7] + 1,
          "the device holds one reference on each bound object");
    d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xff000000 | BACK, 1.0f, 0);

    // 1. The flash's sequence: capture, change, draw, apply.
    IDirect3DSurface9* targetBefore = nullptr;
    d->GetRenderTarget(0, &targetBefore);
    Snapshot before = Take();
    IDirect3DStateBlock9* block = nullptr;
    CHECK(SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL, &block)) && block != nullptr, "CreateStateBlock(D3DSBT_ALL)");
    Snapshot afterCreate = Take();
    CHECK(FirstDifference(before, afterCreate) == (size_t)-1, "creating a block changes no device state");
    for (int i = 0; i < 8; i++) {
        bool bound = i != 2;
        CHECK(Refs(objects[i]) == held[i] + (bound ? 1 : 0), "block holds one reference on %s (%u, device %u)", names[i],
              (unsigned)Refs(objects[i]), (unsigned)held[i]);
    }

    d->BeginScene();
    FlashLikeChanges(o);
    Snapshot changed = Take();
    CHECK(FirstDifference(before, changed) != (size_t)-1, "the flash-like changes do change what the device reports");
    // The overlay: the screen's colour at half alpha over the cleared back buffer.
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    d->SetTexture(0, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    Quad(0x80ffffff);
    d->EndScene();
    // 0x20 / 0x30 / 0x40 at 50% white: (v + 255 * 128/255) -> about (v + 255) / 2
    DWORD during = Pixel(20, 20);
    CHECK(Near(during, 0x009098a0, 3), "overlay drawn at half alpha: %06x, want about 9098a0", (unsigned)during);

    CHECK(SUCCEEDED(block->Apply()), "Apply");
    Snapshot after = Take();
    size_t diff = FirstDifference(before, after);
    CHECK(diff == (size_t)-1, "state after Apply equals state before (first difference at word %zd of %zu)",
          diff == (size_t)-1 ? (ssize_t)-1 : (ssize_t)diff, before.words.size());
    {
        // Light 7 was defined after the capture: Apply sets only the captured lights, so it keeps its definition; it is below the ceiling (483, set by lights 1 / 40 / 482), so DXVK's LightEnable for every recorded index disables it.
        D3DLIGHT9 kept = {};
        BOOL keptEnabled = TRUE;
        CHECK(SUCCEEDED(d->GetLight(7, &kept)) && kept.Type == D3DLIGHT_DIRECTIONAL && kept.Direction.x == 1.0f,
              "a light defined after the capture survives Apply");
        CHECK(SUCCEEDED(d->GetLightEnable(7, &keptEnabled)) && !keptEnabled, "its enable state is unchanged");
    }
    for (int i = 0; i < 8; i++) {
        bool bound = i != 2;
        CHECK(Refs(objects[i]) == held[i] + (bound ? 1 : 0), "after Apply: %s has %u references, want %u", names[i],
              (unsigned)Refs(objects[i]), (unsigned)(held[i] + (bound ? 1 : 0)));
    }
    IDirect3DSurface9* targetAfter = nullptr;
    d->GetRenderTarget(0, &targetAfter);
    CHECK(targetAfter == targetBefore, "the render target is not part of a state block");
    targetAfter->Release();
    targetBefore->Release();

    // 2. The next draw uses the restored state: blending off (full colour), viewport 3,5,40,30 and scissor off. Restore the
    // flash-time texture bindings first? No: the point is that the pre-flash state alone decides this draw.
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000 | BACK, 1.0f, 0);
    d->BeginScene();
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    d->SetVertexShader(nullptr);  // the pre-flash state binds a shader pair: a draw needs the fixed function
    d->SetPixelShader(nullptr);
    Quad(0x80ff0000);
    d->EndScene();
    DWORD drawn = Pixel(20, 20);
    CHECK(Near(drawn, 0x00ff0000, 1), "draw after Apply is opaque (blend off restored): %06x", (unsigned)drawn);
    DWORD outside = Pixel(1, 1);
    // Outside the viewport (the Clear is limited to it too, as Direct3D 9's): what the overlay left, black at half white.
    CHECK(Near(outside, 0x00808080, 1), "Clear and draw after Apply stay inside the restored viewport: %06x outside it",
          (unsigned)outside);

    // 2b. Apply twice (the draw changed the FVF and the shaders): back to the captured state again.
    CHECK(SUCCEEDED(block->Apply()), "second Apply");
    CHECK(FirstDifference(before, Take()) == (size_t)-1, "state after a second Apply equals state before");

    // 3. Capture again takes the current state: the block's old references are dropped, the new ones taken.
    d->SetTexture(2, o.tex[2]);
    d->SetTexture(0, nullptr);
    d->SetRenderState(D3DRS_FOGCOLOR, 0x00abcdef);
    Snapshot second = Take();
    CHECK(SUCCEEDED(block->Capture()), "Capture again");
    CHECK(Refs(o.tex[0]) == held[0] - 1 + 0 + 0 || Refs(o.tex[0]) == base[0],
          "after Capture: tex0 is no longer held by the block or the device (%u, base %u)", (unsigned)Refs(o.tex[0]),
          (unsigned)base[0]);
    CHECK(Refs(o.tex[2]) == base[2] + 2, "after Capture: tex2 held by the device and the block (%u, base %u)",
          (unsigned)Refs(o.tex[2]), (unsigned)base[2]);
    d->SetRenderState(D3DRS_FOGCOLOR, 0);
    d->SetTexture(2, nullptr);
    block->Apply();
    CHECK(FirstDifference(second, Take()) == (size_t)-1, "Apply after Capture restores the second capture");
    CHECK(Refs(o.tex[2]) == base[2] + 2, "after Apply: tex2 held by the device and the block (%u, base %u)",
          (unsigned)Refs(o.tex[2]), (unsigned)base[2]);

    // 4. The block's last reference: everything it held is released; the device keeps its own.
    block->Release();
    CHECK(Refs(o.tex[2]) == base[2] + 1, "block released: tex2 held by the device only (%u, base %u)",
          (unsigned)Refs(o.tex[2]), (unsigned)base[2]);
    CHECK(Refs(o.vb) == base[3] + 1 && Refs(o.vs) == base[6] + 1 && Refs(o.ps) == base[7] + 1,
          "block released: buffers and shaders held by the device only");

    // 5. A block keeps an object alive that the application and the device have let go of.
    IDirect3DTexture9* temp = nullptr;
    d->CreateTexture(4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &temp, nullptr);
    d->SetTexture(5, temp);
    IDirect3DStateBlock9* keeper = nullptr;
    d->CreateStateBlock(D3DSBT_ALL, &keeper);
    d->SetTexture(5, nullptr);
    CHECK(Refs(temp) == 2, "temp texture: application and block (%u)", (unsigned)Refs(temp));
    temp->Release();
    CHECK(SUCCEEDED(keeper->Apply()), "Apply of a block that holds the last reference");
    IDirect3DBaseTexture9* got = nullptr;
    d->GetTexture(5, &got);
    CHECK(got == (IDirect3DBaseTexture9*)temp, "the texture is back on stage 5");
    CHECK(got != nullptr && Refs(got) == 3, "texture: block, device and the Get (%u)", got ? (unsigned)Refs(got) : 0u);
    if (got != nullptr) {
        got->Release();
    }
    keeper->Release();
    d->SetTexture(5, nullptr);  // the last reference goes: must not crash

    // 6. Another device state after the block: a draw in the pre-flash configuration still works.
    d->SetTexture(0, nullptr);
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetViewport(&(const D3DVIEWPORT9&)D3DVIEWPORT9{0, 0, EDGE, EDGE, 0.0f, 1.0f});
    d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff000000 | BACK, 1.0f, 0);
    d->BeginScene();
    Quad(0xff00ff00);
    d->EndScene();
    CHECK(Near(Pixel(30, 30), 0x0000ff00, 1), "a draw after the blocks is as the state says");

    // 7. Lights by index, as DXVK: Apply sets the captured lights and calls LightEnable for every index below the
    // ceiling (the light count at creation), so a light defined after the capture below it keeps its definition and is
    // disabled, one above it is untouched; captured ones are restored, including the enable state. Only VERTEXSTATE and
    // ALL blocks hold lights; a re-Capture keeps the recorded index set.
    {
        D3DLIGHT9 light = {};
        light.Type = D3DLIGHT_POINT;
        light.Position = {1, 1, 1};
        light.Range = 10;
        d->SetLight(100, &light);
        d->LightEnable(100, TRUE);
        IDirect3DStateBlock9* lightBlock = nullptr;
        d->CreateStateBlock(D3DSBT_ALL, &lightBlock);
        light.Position = {2, 2, 2};
        d->SetLight(100, &light);
        d->LightEnable(100, FALSE);
        light.Type = D3DLIGHT_DIRECTIONAL;
        light.Direction = {0, 1, 0};
        d->SetLight(101, &light);
        d->LightEnable(101, TRUE);
        d->SetLight(600, &light);
        d->LightEnable(600, TRUE);
        CHECK(SUCCEEDED(lightBlock->Apply()), "Apply of the light block");
        D3DLIGHT9 got = {};
        BOOL enabled = FALSE;
        CHECK(SUCCEEDED(d->GetLight(100, &got)) && got.Position.x == 1.0f && SUCCEEDED(d->GetLightEnable(100, &enabled)) &&
                  enabled,
              "the captured light 100 is restored (definition and enable)");
        got = {};
        enabled = FALSE;
        CHECK(SUCCEEDED(d->GetLight(101, &got)) && got.Type == D3DLIGHT_DIRECTIONAL && got.Direction.y == 1.0f &&
                  SUCCEEDED(d->GetLightEnable(101, &enabled)) && !enabled,
              "light 101, defined after the capture below the ceiling, keeps its definition and is disabled by Apply");
        got = {};
        enabled = FALSE;
        CHECK(SUCCEEDED(d->GetLight(600, &got)) && got.Type == D3DLIGHT_DIRECTIONAL && SUCCEEDED(d->GetLightEnable(600, &enabled)) &&
                  enabled,
              "light 600, above the ceiling, is untouched by Apply: defined and enabled");
        {
            // Re-Capture: the recorded set is the creation-time one (indices below 483); light 600 is above it, and its
            // definition is taken but not its enable state.
            d->LightEnable(600, TRUE);
            d->LightEnable(101, TRUE);
            CHECK(SUCCEEDED(lightBlock->Capture()), "re-Capture");
            d->LightEnable(600, FALSE);
            d->LightEnable(101, FALSE);
            lightBlock->Apply();
            BOOL on101 = FALSE, on600 = TRUE;
            d->GetLightEnable(101, &on101);
            d->GetLightEnable(600, &on600);
            CHECK(on101, "after re-Capture, light 101 (recorded index) is restored enabled");
            CHECK(!on600, "after re-Capture, light 600 (not a recorded index) is not restored");
            // PIXELSTATE blocks leave the lights alone.
            IDirect3DStateBlock9* pixelBlock = nullptr;
            d->CreateStateBlock(D3DSBT_PIXELSTATE, &pixelBlock);
            d->LightEnable(101, FALSE);
            pixelBlock->Apply();
            d->GetLightEnable(101, &on101);
            CHECK(!on101, "a PIXELSTATE block does not touch the lights");
            pixelBlock->Release();
        }
        lightBlock->Release();
        d->LightEnable(100, FALSE);
        d->LightEnable(101, FALSE);
        d->LightEnable(600, FALSE);
    }

    // 8. Uploads into a render target before any draw: the target's pending zero clear must not erase them, and a new
    // target with no upload reads zero. UpdateSurface, then UpdateTexture, then a partial UpdateSurface.
    {
        IDirect3DTexture9* rt[3] = {};
        IDirect3DSurface9* rtSurface[3] = {};
        for (int i = 0; i < 3; i++) {
            d->CreateTexture(8, 8, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &rt[i], nullptr);
            if (rt[i] != nullptr) {
                rt[i]->GetSurfaceLevel(0, &rtSurface[i]);
            }
        }
        CHECK(rt[0] && rt[1] && rt[2] && rtSurface[0] && rtSurface[1] && rtSurface[2], "render target textures created");
        IDirect3DSurface9* source = nullptr;
        d->CreateOffscreenPlainSurface(8, 8, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &source, nullptr);
        IDirect3DTexture9* sourceTexture = nullptr;
        d->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sourceTexture, nullptr);
        IDirect3DSurface9* back = nullptr;
        d->CreateOffscreenPlainSurface(8, 8, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &back, nullptr);
        if (rt[0] && rt[1] && rt[2] && source && sourceTexture && back) {
            auto Fill = [](IDirect3DSurface9* surface, DWORD value) {
                D3DLOCKED_RECT locked;
                surface->LockRect(&locked, nullptr, 0);
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x] = value;
                    }
                }
                surface->UnlockRect();
            };
            auto Read = [&](IDirect3DSurface9* from, int x, int y) {
                d->GetRenderTargetData(from, back);
                D3DLOCKED_RECT locked;
                back->LockRect(&locked, nullptr, D3DLOCK_READONLY);
                DWORD value = ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x];
                back->UnlockRect();
                return value;
            };
            Fill(source, 0xff336699);
            CHECK(SUCCEEDED(d->UpdateSurface(source, nullptr, rtSurface[0], nullptr)), "UpdateSurface into a render target");
            CHECK(Read(rtSurface[0], 3, 4) == 0xff336699 && Read(rtSurface[0], 0, 0) == 0xff336699,
                  "UpdateSurface data survives in a new render target: %08x", (unsigned)Read(rtSurface[0], 3, 4));
            IDirect3DSurface9* level0 = nullptr;
            sourceTexture->GetSurfaceLevel(0, &level0);
            Fill(level0, 0xff884422);
            level0->Release();
            CHECK(SUCCEEDED(d->UpdateTexture(sourceTexture, rt[1])), "UpdateTexture into a render target");
            CHECK(Read(rtSurface[1], 5, 2) == 0xff884422, "UpdateTexture data survives in a new render target: %08x",
                  (unsigned)Read(rtSurface[1], 5, 2));
            CHECK(Read(rtSurface[2], 3, 4) == 0 && Read(rtSurface[2], 7, 7) == 0, "a new render target with no upload reads zero: %08x",
                  (unsigned)Read(rtSurface[2], 3, 4));
            // Partial upload into another fresh target: the rectangle holds the data, the rest is zero.
            IDirect3DTexture9* part = nullptr;
            IDirect3DSurface9* partSurface = nullptr;
            d->CreateTexture(8, 8, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &part, nullptr);
            if (part != nullptr) {
                part->GetSurfaceLevel(0, &partSurface);
                RECT rect = {2, 2, 6, 6};
                POINT at = {2, 2};
                CHECK(SUCCEEDED(d->UpdateSurface(source, &rect, partSurface, &at)), "partial UpdateSurface");
                CHECK(Read(partSurface, 3, 3) == 0xff336699 && Read(partSurface, 0, 0) == 0 && Read(partSurface, 7, 7) == 0,
                      "partial upload: inside %08x, outside %08x", (unsigned)Read(partSurface, 3, 3),
                      (unsigned)Read(partSurface, 0, 0));
                partSurface->Release();
                part->Release();
            }
        }
        for (int i = 0; i < 3; i++) {
            if (rtSurface[i]) rtSurface[i]->Release();
            if (rt[i]) rt[i]->Release();
        }
        if (source) source->Release();
        if (sourceTexture) sourceTexture->Release();
        if (back) back->Release();
    }

    // 9. A MANAGED texture whose CPU copies were freed after the upload: a lock of another level than the first
    // re-locked one reads the GPU back, so a partial write keeps the rest of the level (it used to get zeros).
    {
        IDirect3DTexture9* tex = nullptr;
        d->CreateTexture(8, 8, 2, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
        CHECK(tex != nullptr, "managed texture created");
        if (tex != nullptr) {
            for (UINT level = 0; level < 2; level++) {
                D3DLOCKED_RECT locked;
                tex->LockRect(level, &locked, nullptr, 0);
                for (UINT y = 0; y < 8 >> level; y++) {
                    for (UINT x = 0; x < 8 >> level; x++) {
                        ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x] = 0xff102030 + level;
                    }
                }
                tex->UnlockRect(level);
            }
            d->SetTexture(0, tex);  // the upload frees the CPU copies
            Quad(0xff000000);
            D3DLOCKED_RECT locked;
            tex->LockRect(0, &locked, nullptr, D3DLOCK_READONLY);  // the first re-lock
            tex->UnlockRect(0);
            RECT part = {1, 1, 2, 2};
            tex->LockRect(1, &locked, &part, 0);  // another level, partial
            *(DWORD*)locked.pBits = 0xff405060;
            tex->UnlockRect(1);
            tex->LockRect(1, &locked, nullptr, D3DLOCK_READONLY);
            DWORD edge = ((DWORD*)locked.pBits)[0];
            DWORD inside = *(DWORD*)((BYTE*)locked.pBits + locked.Pitch + 4);
            tex->UnlockRect(1);
            CHECK(edge == 0xff102031 && inside == 0xff405060, "partial lock of a freed level keeps its contents: %08x %08x",
                  (unsigned)edge, (unsigned)inside);
            d->SetTexture(0, nullptr);
            tex->Release();
        }
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0;
}
