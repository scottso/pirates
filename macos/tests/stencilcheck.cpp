// Tests of d3d9metal's stencil masks and culling against Direct3D 9's rules, through the device itself (the spyglass lens
// of the game: a mask pass with TEST_ALWAYS / REPLACE and nothing written to the colour, a lens pass with TEST_EQUAL;
// the sword trails: alpha blending with DRAW_BOTH, which is D3DCULL_NONE). Needs a GPU and the Metal build of the
// renderer (build with --target stencilcheck; run from the build directory):
//
//   stencilcheck
#include <SDL3/SDL.h>
#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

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
static IDirect3DDevice9* g_device;
static IDirect3DSurface9* g_readback;

struct Vertex {
    float x, y, z, rhw;
    DWORD color;
};

// A quad over the columns [x0, x1) of the target, all rows, two triangles. Clockwise on the screen (y is down) when
// clockwise is true, else counter-clockwise.
static void Quad(int x0, int x1, DWORD color, bool clockwise = true, float z = 0.5f) {
    Vertex tl = {(float)x0, 0, z, 1, color}, tr = {(float)x1, 0, z, 1, color};
    Vertex bl = {(float)x0, (float)EDGE, z, 1, color}, br = {(float)x1, (float)EDGE, z, 1, color};
    Vertex cw[6] = {tl, tr, bl, tr, br, bl};
    Vertex ccw[6] = {tl, bl, tr, tr, bl, br};
    g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    g_device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, clockwise ? cw : ccw, sizeof(Vertex));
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

static const DWORD BACK = 0x00203040;
static const DWORD GREEN = 0x0000ff00;

static void FixedState() {
    IDirect3DDevice9* d = g_device;
    d->SetTexture(0, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
}

static void Clear(DWORD flags) {
    g_device->Clear(0, nullptr, flags, 0xff000000 | BACK, 1.0f, 0);
}

// SpyGlass::CreateModel's mask: stencil TEST_ALWAYS, REPLACE with reference 1, no z test or write, blend ZERO / ONE
// (the colour is untouched), alpha test GREATEREQUAL 128; or, with the colour write mask 0 instead, no alpha test.
static void MaskState(bool blendZeroOne) {
    IDirect3DDevice9* d = g_device;
    FixedState();
    d->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    d->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    if (blendZeroOne) {
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO);
        d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        d->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        d->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
        d->SetRenderState(D3DRS_ALPHAREF, 128);
    } else {
        d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    }
}

// The lens: stencil TEST_EQUAL with reference 1, everything kept.
static void LensState() {
    IDirect3DDevice9* d = g_device;
    FixedState();
    d->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    d->SetRenderState(D3DRS_STENCILREF, 1);
    d->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
}

// The mask over the left half (alpha 255) and the right half (alpha 0), then (readback = a pass end in between) the lens
// over everything: the lens shows on the left only.
static void LensCase(const char* name, bool blendZeroOne, bool readbackBetween) {
    std::printf("== %s\n", name);
    g_device->BeginScene();
    Clear(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
    MaskState(blendZeroOne);
    Quad(0, EDGE / 2, 0xffffffff);
    Quad(EDGE / 2, EDGE, 0x00ffffff);
    if (readbackBetween) {
        g_device->EndScene();
        CHECK(Near(Pixel(16, 32), BACK) && Near(Pixel(48, 32), BACK), "the mask pass changed the colour: %06x %06x",
              (unsigned)Pixel(16, 32), (unsigned)Pixel(48, 32));
        g_device->BeginScene();
    }
    LensState();
    Quad(0, EDGE, 0xff00ff00);
    g_device->EndScene();
    DWORD left = Pixel(16, 32), right = Pixel(48, 32);
    if (blendZeroOne) {
        CHECK(Near(left, GREEN), "lens, masked half: %06x, want %06x", (unsigned)left, (unsigned)GREEN);
        CHECK(Near(right, BACK), "lens, alpha-tested-out half: %06x, want the back colour %06x", (unsigned)right,
              (unsigned)BACK);
    } else {
        // No alpha test: both halves wrote the stencil.
        CHECK(Near(left, GREEN) && Near(right, GREEN), "lens over a colour-masked mask: %06x %06x", (unsigned)left,
              (unsigned)right);
    }
}

// A stencil clear after the mask: the lens must show nothing. through: 0 a clear in the pass that has drawn (a quad), 1 a
// clear in a fresh pass (a load action), 2 a clear of the stencil alone.
static void ClearCase(const char* name, int through) {
    std::printf("== %s\n", name);
    g_device->BeginScene();
    Clear(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
    MaskState(true);
    Quad(0, EDGE, 0xffffffff);
    if (through != 0) {
        g_device->EndScene();
        Pixel(0, 0);  // the readback ends the pass
        g_device->BeginScene();
    }
    if (through == 2) {
        g_device->Clear(0, nullptr, D3DCLEAR_STENCIL, 0, 1.0f, 0);
    } else {
        g_device->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
    }
    LensState();
    Quad(0, EDGE, 0xff00ff00);
    g_device->EndScene();
    CHECK(Near(Pixel(32, 32), BACK), "the lens drew after the stencil was cleared: %06x", (unsigned)Pixel(32, 32));
}

// The trail: SRCALPHA / INVSRCALPHA blend, z test on and no z write, the cull mode as given; a quad of each winding.
static void TrailCase(const char* name, D3DCULL cull, bool wantCw, bool wantCcw) {
    std::printf("== %s\n", name);
    g_device->BeginScene();
    g_device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0xff800000, 1.0f, 0);
    FixedState();
    g_device->SetRenderState(D3DRS_ZENABLE, TRUE);
    g_device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    g_device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    g_device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    g_device->SetRenderState(D3DRS_CULLMODE, cull);
    Quad(0, EDGE / 2, 0x4000ff00, true);
    Quad(EDGE / 2, EDGE, 0x4000ff00, false);
    g_device->EndScene();
    // dst (0x80, 0, 0), src (0, 0xff, 0) at alpha 0x40: (0x80 * 191 / 255, 0xff * 64 / 255, 0) = (96, 64, 0)
    const DWORD blended = 0x00604000, plain = 0x00800000;
    DWORD cw = Pixel(16, 32), ccw = Pixel(48, 32);
    CHECK(Near(cw, wantCw ? blended : plain, 2), "clockwise quad: %06x, want %06x", (unsigned)cw,
          wantCw ? (unsigned)blended : (unsigned)plain);
    CHECK(Near(ccw, wantCcw ? blended : plain, 2), "counter-clockwise quad: %06x, want %06x", (unsigned)ccw,
          wantCcw ? (unsigned)blended : (unsigned)plain);
}

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_Window* window = SDL_CreateWindow("stencilcheck", EDGE, EDGE, SDL_WINDOW_METAL | SDL_WINDOW_HIDDEN);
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
    g_device->CreateOffscreenPlainSurface(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g_readback, nullptr);

    LensCase("lens: mask by blend ZERO / ONE and alpha test, one pass", true, false);
    LensCase("lens: mask by blend ZERO / ONE and alpha test, the stencil kept across a pass end", true, true);
    LensCase("lens: mask by colour write mask 0, one pass", false, false);
    LensCase("lens: mask by colour write mask 0, the stencil kept across a pass end", false, true);
    ClearCase("stencil cleared after the mask, in the pass that drew (a quad)", 0);
    ClearCase("stencil and z cleared in a fresh pass (load action)", 1);
    ClearCase("stencil alone cleared in a fresh pass", 2);
    TrailCase("cull none: both windings drawn", D3DCULL_NONE, true, true);
    TrailCase("cull CW: clockwise on the screen culled", D3DCULL_CW, false, true);
    TrailCase("cull CCW: counter-clockwise on the screen culled", D3DCULL_CCW, true, false);

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0;
}
