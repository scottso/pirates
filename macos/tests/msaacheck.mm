// Tests of d3d9metal's multisampling, through the device itself (build with --target msaacheck; run from the build
// directory):
//
//   msaacheck
//
// The back buffer and the automatic depth buffer are multisampled when the present parameters ask (or when
// PIRATES_D3D9METAL_MSAA does: the test sets the parameters itself and ignores the variable's absence, but unset it for
// the 1x steps, which Reset to D3DMULTISAMPLE_NONE). Checks CheckDeviceMultiSampleType, that a diagonal triangle's edge
// pixels get intermediate values at 4x and none at 1x, StretchRect onto the multisampled back buffer, Clear with
// rectangles, and a multisampled render target resolved by StretchRect. Needs a GPU and the Metal build of the renderer.
// Plain C++ (no Apple headers: the game's Windows types would collide with them), in an .mm file only for the build.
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
static IDirect3D9* g_d3d;
static IDirect3DDevice9* g_device;
static IDirect3DSurface9* g_readback;
static D3DPRESENT_PARAMETERS g_pp;

struct Vertex {
    float x, y, z, rhw;
    DWORD color;
};

static void Triangle(DWORD color) {
    // The diagonal runs from (EDGE, 0) to (0, EDGE) at an angle that no pixel edge lines up with: (EDGE - 0.5, 0) to
    // (0, EDGE - 0.5) has a 1:1 slope through pixel corners, so shift one vertex to make a shallow edge.
    Vertex v[3] = {{0.0f, 0.0f, 0.5f, 1, color}, {(float)EDGE, 0.0f, 0.5f, 1, color}, {0.0f, EDGE * 0.7f, 0.5f, 1, color}};
    g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    g_device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, v, sizeof(Vertex));
}

// The whole of a render target as RGB (alpha dropped).
static bool ReadTarget(IDirect3DSurface9* target, DWORD* pixels) {
    if (FAILED(g_device->GetRenderTargetData(target, g_readback))) {
        return false;
    }
    D3DLOCKED_RECT locked;
    if (FAILED(g_readback->LockRect(&locked, nullptr, D3DLOCK_READONLY))) {
        return false;
    }
    for (int y = 0; y < EDGE; y++) {
        for (int x = 0; x < EDGE; x++) {
            pixels[y * EDGE + x] = ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x] & 0xffffff;
        }
    }
    g_readback->UnlockRect();
    return true;
}

static bool ReadBackBuffer(DWORD* pixels) {
    IDirect3DSurface9* target = nullptr;
    g_device->GetRenderTarget(0, &target);
    bool ok = target != nullptr && ReadTarget(target, pixels);
    if (target != nullptr) {
        target->Release();
    }
    return ok;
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

// Pixels whose grey level is neither black nor white (a blend of the two: a partly covered edge pixel).
static int Intermediate(const DWORD* pixels) {
    int count = 0;
    for (int i = 0; i < EDGE * EDGE; i++) {
        DWORD g = pixels[i] & 0xff;
        if (g > 2 && g < 253) {
            count++;
        }
    }
    return count;
}

static void Clear(DWORD color) {
    g_device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, color, 1.0f, 0);
}

static void TestCaps() {
    DWORD quality = 99;
    CHECK(g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, D3DMULTISAMPLE_NONE, &quality) == D3D_OK &&
              quality == 1,
          "NONE is available with one quality level");
    for (int samples : {2, 4}) {
        quality = 99;
        HRESULT hr = g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, (D3DMULTISAMPLE_TYPE)samples,
                                                       &quality);
        CHECK(hr == D3D_OK && quality == 1, "%dx on X8R8G8B8: %08x, quality %lu", samples, (unsigned)hr, (unsigned long)quality);
        hr = g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_D24S8, TRUE, (D3DMULTISAMPLE_TYPE)samples, nullptr);
        CHECK(hr == D3D_OK, "%dx on D24S8: %08x", samples, (unsigned)hr);
    }
    HRESULT hr = g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, D3DMULTISAMPLE_NONMASKABLE, nullptr);
    CHECK(hr == D3DERR_NOTAVAILABLE, "NONMASKABLE is refused: %08x", (unsigned)hr);
    hr = g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, D3DMULTISAMPLE_16_SAMPLES, nullptr);
    CHECK(hr == D3DERR_NOTAVAILABLE, "16x is refused: %08x", (unsigned)hr);
    hr = g_d3d->CheckDeviceMultiSampleType(0, D3DDEVTYPE_HAL, D3DFMT_DXT1, TRUE, D3DMULTISAMPLE_4_SAMPLES, nullptr);
    CHECK(hr == D3DERR_NOTAVAILABLE, "4x on a compressed format is refused: %08x", (unsigned)hr);
}

// The triangle's pixels: inside white, outside black, and edge pixels blended only when multisampled.
static void TestTriangle(bool multisampled) {
    const char* label = multisampled ? "4x" : "1x";
    g_device->BeginScene();
    Clear(0x000000);
    Triangle(0xffffffff);
    g_device->EndScene();
    DWORD pixels[EDGE * EDGE];
    CHECK(ReadBackBuffer(pixels), "%s: back buffer read", label);
    CHECK(Near(pixels[5 * EDGE + 5], 0xffffff), "%s: inside is white: %06x", label, (unsigned)pixels[5 * EDGE + 5]);
    CHECK(Near(pixels[(EDGE - 3) * EDGE + (EDGE - 3)], 0x000000), "%s: outside is black: %06x", label,
          (unsigned)pixels[(EDGE - 3) * EDGE + (EDGE - 3)]);
    int edge = Intermediate(pixels);
    if (multisampled) {
        CHECK(edge >= 30, "4x: %d intermediate edge pixels (expected a covered diagonal's worth)", edge);
    } else {
        CHECK(edge == 0, "1x: %d intermediate pixels (expected none)", edge);
    }
}

// A render target filled green, StretchRect'ed onto the back buffer, then a Clear with rectangles over it.
static void TestStretchAndClear(const char* label) {
    IDirect3DSurface9* source = nullptr;
    IDirect3DSurface9* backBuffer = nullptr;
    g_device->GetRenderTarget(0, &backBuffer);
    g_device->CreateRenderTarget(16, 16, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &source, nullptr);
    CHECK(source != nullptr, "%s: source render target", label);
    if (source == nullptr || backBuffer == nullptr) {
        return;
    }
    g_device->BeginScene();
    Clear(0x000000);
    g_device->SetRenderTarget(0, source);
    g_device->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00ff00, 1.0f, 0);
    g_device->SetRenderTarget(0, backBuffer);
    RECT to = {8, 8, 24, 24};
    HRESULT hr = g_device->StretchRect(source, nullptr, backBuffer, &to, D3DTEXF_POINT);
    CHECK(SUCCEEDED(hr), "%s: StretchRect onto the back buffer: %08x", label, (unsigned)hr);
    g_device->EndScene();
    DWORD pixels[EDGE * EDGE];
    CHECK(ReadBackBuffer(pixels), "%s: read after StretchRect", label);
    CHECK(Near(pixels[10 * EDGE + 10], 0x00ff00), "%s: StretchRect inside is green: %06x", label, (unsigned)pixels[10 * EDGE + 10]);
    CHECK(Near(pixels[7 * EDGE + 7], 0x000000) && Near(pixels[24 * EDGE + 24], 0x000000), "%s: StretchRect leaves the outside: %06x %06x",
          label, (unsigned)pixels[7 * EDGE + 7], (unsigned)pixels[24 * EDGE + 24]);

    // Clear with rectangles over the drawn contents (and a depth clear in the same rectangles).
    g_device->BeginScene();
    D3DRECT rects[2] = {{16, 16, 40, 24}, {50, 50, 60, 60}};
    g_device->Clear(2, rects, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x0000ff, 1.0f, 0);
    g_device->EndScene();
    CHECK(ReadBackBuffer(pixels), "%s: read after Clear", label);
    CHECK(Near(pixels[20 * EDGE + 30], 0x0000ff), "%s: Clear rect 1 is blue: %06x", label, (unsigned)pixels[20 * EDGE + 30]);
    CHECK(Near(pixels[55 * EDGE + 55], 0x0000ff), "%s: Clear rect 2 is blue: %06x", label, (unsigned)pixels[55 * EDGE + 55]);
    CHECK(Near(pixels[10 * EDGE + 10], 0x00ff00), "%s: Clear leaves the StretchRect outside its rectangles: %06x", label,
          (unsigned)pixels[10 * EDGE + 10]);
    CHECK(Near(pixels[30 * EDGE + 30], 0x000000), "%s: Clear leaves the rest: %06x", label, (unsigned)pixels[30 * EDGE + 30]);
    source->Release();
    backBuffer->Release();
}

// A multisampled render target (no depth) drawn into, then resolved by StretchRect into a plain one.
static void TestMultisampledTarget() {
    IDirect3DSurface9* samples = nullptr;
    IDirect3DSurface9* plain = nullptr;
    IDirect3DSurface9* backBuffer = nullptr;
    IDirect3DSurface9* depth = nullptr;
    g_device->GetRenderTarget(0, &backBuffer);
    g_device->GetDepthStencilSurface(&depth);
    HRESULT hr = g_device->CreateRenderTarget(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_4_SAMPLES, 0, FALSE, &samples, nullptr);
    CHECK(SUCCEEDED(hr) && samples != nullptr, "4x render target created: %08x", (unsigned)hr);
    hr = g_device->CreateRenderTarget(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &plain, nullptr);
    if (samples != nullptr && plain != nullptr) {
        D3DSURFACE_DESC desc;
        samples->GetDesc(&desc);
        CHECK(desc.MultiSampleType == D3DMULTISAMPLE_4_SAMPLES, "the render target reports 4 samples: %d", (int)desc.MultiSampleType);
        g_device->BeginScene();
        g_device->SetRenderTarget(0, samples);
        g_device->SetDepthStencilSurface(nullptr);
        g_device->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_device->Clear(0, nullptr, D3DCLEAR_TARGET, 0x000000, 1.0f, 0);
        Triangle(0xffffffff);
        hr = g_device->StretchRect(samples, nullptr, plain, nullptr, D3DTEXF_NONE);
        CHECK(SUCCEEDED(hr), "StretchRect resolves the 4x target: %08x", (unsigned)hr);
        g_device->EndScene();
        DWORD pixels[EDGE * EDGE];
        CHECK(ReadTarget(plain, pixels), "resolved target read");
        CHECK(Near(pixels[5 * EDGE + 5], 0xffffff), "resolved inside is white: %06x", (unsigned)pixels[5 * EDGE + 5]);
        int edge = Intermediate(pixels);
        CHECK(edge >= 30, "resolved target: %d intermediate edge pixels", edge);
        // A mismatched depth buffer (4x colour, depth bound with the back buffer's count) must not crash or fail validation.
        g_device->SetDepthStencilSurface(depth);
        g_device->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_device->BeginScene();
        Triangle(0xff00ff00);
        g_device->EndScene();
        g_device->SetDepthStencilSurface(depth);
    }
    g_device->SetRenderTarget(0, backBuffer);
    g_device->SetDepthStencilSurface(depth);
    g_device->SetRenderState(D3DRS_ZENABLE, TRUE);
    if (samples != nullptr) samples->Release();
    if (plain != nullptr) plain->Release();
    if (backBuffer != nullptr) backBuffer->Release();
    if (depth != nullptr) depth->Release();
}

// Alpha-to-coverage (plan section 7): the alpha-tested quad with a gradient must give intermediate coverage under A2C and a
// hard cut with PIRATES_D3D9METAL_A2C=0. Not written until the A2C step lands.
static void TestAlphaToCoverage() {
}

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    SDL_Window* window = SDL_CreateWindow("msaacheck", EDGE, EDGE, SDL_WINDOW_METAL | SDL_WINDOW_HIDDEN);
    if (window == nullptr) {
        std::printf("SDL_CreateWindow: %s\n", SDL_GetError());
        return 2;
    }
    g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
    g_pp = {};
    g_pp.BackBufferWidth = g_pp.BackBufferHeight = EDGE;
    g_pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    g_pp.BackBufferCount = 1;
    g_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_pp.Windowed = TRUE;
    g_pp.hDeviceWindow = (HWND)window;
    g_pp.EnableAutoDepthStencil = TRUE;
    g_pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    g_pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    g_pp.MultiSampleType = D3DMULTISAMPLE_4_SAMPLES;
    HRESULT hr = g_d3d->CreateDevice(0, D3DDEVTYPE_HAL, (HWND)window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_pp, &g_device);
    if (FAILED(hr)) {
        std::printf("CreateDevice: %08x\n", (unsigned)hr);
        return 2;
    }
    g_device->CreateOffscreenPlainSurface(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g_readback, nullptr);

    std::printf("caps\n");
    TestCaps();
    std::printf("4x device\n");
    {
        IDirect3DSurface9* depth = nullptr;
        g_device->GetDepthStencilSurface(&depth);
        D3DSURFACE_DESC desc = {};
        if (depth != nullptr) {
            depth->GetDesc(&desc);
            depth->Release();
        }
        CHECK(desc.MultiSampleType == D3DMULTISAMPLE_4_SAMPLES, "the automatic depth buffer reports 4 samples: %d", (int)desc.MultiSampleType);
    }
    TestTriangle(true);
    TestStretchAndClear("4x");
    TestMultisampledTarget();
    TestAlphaToCoverage();

    std::printf("Reset to 1x\n");
    g_pp.MultiSampleType = D3DMULTISAMPLE_NONE;
    hr = g_device->Reset(&g_pp);
    CHECK(SUCCEEDED(hr), "Reset to NONE: %08x", (unsigned)hr);
    if (!getenv("PIRATES_D3D9METAL_MSAA")) {
        TestTriangle(false);
        TestStretchAndClear("1x");
    } else {
        std::printf("  (PIRATES_D3D9METAL_MSAA is set: the 1x steps are skipped)\n");
    }

    std::printf("Reset to 4x\n");
    g_pp.MultiSampleType = D3DMULTISAMPLE_4_SAMPLES;
    hr = g_device->Reset(&g_pp);
    CHECK(SUCCEEDED(hr), "Reset to 4x: %08x", (unsigned)hr);
    TestTriangle(true);

    g_readback->Release();
    g_device->Release();
    g_d3d->Release();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
