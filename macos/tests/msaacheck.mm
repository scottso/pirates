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
#include <string>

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
static void AlphaGradient();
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
        // A real mismatch: a 1x render target with the 4x automatic depth bound. Clear (colour and depth) and Draw must work
        // (the depth is not used for the draw), and the colour must be right.
        g_device->SetRenderTarget(0, plain);
        g_device->SetDepthStencilSurface(depth);
        g_device->SetRenderState(D3DRS_ZENABLE, TRUE);
        g_device->BeginScene();
        hr = g_device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x000000, 1.0f, 0);
        CHECK(SUCCEEDED(hr), "Clear of a 1x target with the 4x depth bound: %08x", (unsigned)hr);
        Triangle(0xff00ff00);
        g_device->EndScene();
        CHECK(ReadTarget(plain, pixels), "mismatch: target read");
        CHECK(Near(pixels[5 * EDGE + 5], 0x00ff00), "mismatch: 1x target with 4x depth draws: %06x", (unsigned)pixels[5 * EDGE + 5]);
        CHECK(Near(pixels[(EDGE - 2) * EDGE + EDGE - 2], 0x000000), "mismatch: outside the triangle is cleared: %06x",
              (unsigned)pixels[(EDGE - 2) * EDGE + EDGE - 2]);
        // Alpha test on a 1x target: no alpha-to-coverage, a hard cut.
        AlphaGradient();
        CHECK(ReadTarget(plain, pixels), "1x gradient read");
        CHECK(Intermediate(pixels) == 0, "alpha test on a 1x target cuts hard (%d intermediate)", Intermediate(pixels));
        g_device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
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

// Alpha-to-coverage: an alpha-tested quad (ALPHAREF 0x80, GREATEREQUAL, no blending) whose vertex alpha runs from 0 to 255
// across the target. Black where the alpha is below the reference, white above. With A2C the edge pixels get partial
// coverage (the alpha is sharpened to about a pixel's ramp, and the discard is compiled out); with the discard, which
// PIRATES_D3D9METAL_A2C=0 keeps, they do not. The variable is read once, so the hard cut runs in a second process
// (this program with --hard).
static void AlphaGradient() {
    struct V {
        float x, y, z, rhw;
        DWORD color;
    };
    // Larger than the target, so no quad edge is visible (the pre-transformed half pixel would show in the first row).
    const float lo = -2.0f, hi = EDGE + 2.0f;
    V v[4] = {{lo, lo, 0.5f, 1, 0x00ffffff}, {hi, lo, 0.5f, 1, 0xffffffff},
              {lo, hi, 0.5f, 1, 0x00ffffff}, {hi, hi, 0.5f, 1, 0xffffffff}};
    g_device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
    g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    g_device->SetRenderState(D3DRS_ALPHAREF, 0x80);
    g_device->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    g_device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    g_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    g_device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    g_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    g_device->BeginScene();
    Clear(0x000000);
    g_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(V));
    g_device->EndScene();
}

// Constant alpha equal to ALPHAREF: GREATER discards (black), GREATEREQUAL keeps fully (white), with A2C as without.
static void TestFlatAlpha() {
    struct V {
        float x, y, z, rhw;
        DWORD color;
    };
    const float lo = -2.0f, hi = EDGE + 2.0f;
    V v[4] = {{lo, lo, 0.5f, 1, 0x80ffffff}, {hi, lo, 0.5f, 1, 0x80ffffff},
              {lo, hi, 0.5f, 1, 0x80ffffff}, {hi, hi, 0.5f, 1, 0x80ffffff}};
    static DWORD pixels[EDGE * EDGE];
    for (int i = 0; i < 2; i++) {
        D3DCMPFUNC func = i == 0 ? D3DCMP_GREATER : D3DCMP_GREATEREQUAL;
        g_device->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
        g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_device->SetRenderState(D3DRS_ALPHAREF, 0x80);
        g_device->SetRenderState(D3DRS_ALPHAFUNC, func);
        g_device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        g_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        g_device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        g_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
        g_device->BeginScene();
        Clear(0x000000);
        g_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(V));
        g_device->EndScene();
        CHECK(ReadBackBuffer(pixels), "flat alpha: read back");
        DWORD expect = i == 0 ? 0x000000 : 0xffffff;
        CHECK(Near(pixels[20 * EDGE + 20], expect), "flat alpha == ref, %s: %06x (want %06x)", i == 0 ? "GREATER" : "GREATEREQUAL",
              (unsigned)pixels[20 * EDGE + 20], (unsigned)expect);
    }
    g_device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
}

static void TestAlphaToCoverage(bool hard) {
    const char* label = hard ? "A2C off" : "A2C";
    AlphaGradient();
    static DWORD pixels[EDGE * EDGE];
    CHECK(ReadBackBuffer(pixels), "%s: read back", label);
    CHECK(pixels[10 * EDGE + 2] == 0x000000, "%s: far below the reference is black: %06x", label, (unsigned)pixels[10 * EDGE + 2]);
    CHECK(pixels[10 * EDGE + EDGE - 3] == 0xffffff, "%s: far above the reference is white: %06x", label,
          (unsigned)pixels[10 * EDGE + EDGE - 3]);
    int partial = Intermediate(pixels);
    if (hard) {
        CHECK(partial == 0, "%s: the alpha test cuts hard (%d intermediate pixels)", label, partial);
    } else {
        CHECK(partial >= EDGE / 2, "%s: the cut has partial coverage (%d intermediate pixels)", label, partial);
        // The cut stays where ALPHAREF puts it (x = 32, where the alpha is 128): a column well to either side is not touched.
        int stray = 0;
        for (int y = 0; y < EDGE; y++) {
            for (int x = 0; x < EDGE; x++) {
                DWORD g = pixels[y * EDGE + x] & 0xff;
                if (g > 2 && g < 253 && (x < 28 || x > 36)) stray++;
            }
        }
        CHECK(stray == 0, "%s: partial pixels only around the reference (%d outside)", label, stray);
    }
    g_device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
}


// Texture LOD bias. A 128x128 texture with a distinct colour per mip (0 red, 1 green, 2 blue, ...) drawn on a 64x64 pixel
// quad at LOD 1 exactly (two texels a pixel), trilinear. Without supersampling the pixel is the green mip. Supersampling
// biases the LOD by -0.5 at 2x and -1 at 4x (upstream's DXVK samplerLodBias): 50 / 50 red and green at 2x, red at 4x.
// Drawn once with the fixed-function pipeline and once with a ps_1_1 shader (tex t0; mov r0, t0), whose key bits differ.
static IDirect3DTexture9* MakeMipTexture() {
    IDirect3DTexture9* texture = nullptr;
    if (FAILED(g_device->CreateTexture(128, 128, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr)) || texture == nullptr) {
        return nullptr;
    }
    static const DWORD colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00, 0xff00ffff, 0xffff00ff, 0xffffffff, 0xff808080};
    for (UINT level = 0; level < texture->GetLevelCount() && level < 8; level++) {
        D3DLOCKED_RECT locked;
        D3DSURFACE_DESC desc;
        texture->GetLevelDesc(level, &desc);
        if (FAILED(texture->LockRect(level, &locked, nullptr, 0))) {
            texture->Release();
            return nullptr;
        }
        for (UINT y = 0; y < desc.Height; y++) {
            for (UINT x = 0; x < desc.Width; x++) {
                ((DWORD*)((BYTE*)locked.pBits + y * locked.Pitch))[x] = colors[level];
            }
        }
        texture->UnlockRect(level);
    }
    return texture;
}

// samples: the pass's sample count (0: no supersampling, expect the green mip).
static void TestLodBias(int samples) {
    IDirect3DTexture9* texture = MakeMipTexture();
    CHECK(texture != nullptr, "LOD bias: the mip texture");
    if (texture == nullptr) return;
    static const DWORD psCode[] = {0xFFFF0101, 0x00000042, 0xB00F0000, 0x00000001, 0x800F0000, 0xB0E40000, 0x0000FFFF};
    IDirect3DPixelShader9* shader = nullptr;
    HRESULT hr = g_device->CreatePixelShader(psCode, &shader);
    CHECK(SUCCEEDED(hr) && shader != nullptr, "LOD bias: CreatePixelShader %08x", (unsigned)hr);
    struct V {
        float x, y, z, rhw, u, v;
    };
    const float e = (float)EDGE;
    V quad[4] = {{0, 0, 0.5f, 1, 0, 0}, {e, 0, 0.5f, 1, 1, 0}, {0, e, 0.5f, 1, 0, 1}, {e, e, 0.5f, 1, 1, 1}};
    g_device->SetTexture(0, texture);
    g_device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    g_device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    g_device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    g_device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    g_device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    g_device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    g_device->SetRenderState(D3DRS_ZENABLE, FALSE);
    g_device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    g_device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    g_device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    g_device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    g_device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    // The expected red and green channels (0-255).
    int wantRed = samples == 0 ? 0 : samples == 2 ? 128 : 255;
    int wantGreen = samples == 0 ? 255 : samples == 2 ? 128 : 0;
    static DWORD pixels[EDGE * EDGE];
    for (int pass = 0; pass < 2; pass++) {
        const char* label = pass == 0 ? "fixed-function" : "ps_1_1";
        g_device->SetPixelShader(pass == 0 ? nullptr : shader);
        g_device->BeginScene();
        Clear(0x000000);
        g_device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(V));
        g_device->EndScene();
        CHECK(ReadBackBuffer(pixels), "LOD bias %s: read back", label);
        DWORD p = pixels[40 * EDGE + 20];
        int red = (p >> 16) & 0xff, green = (p >> 8) & 0xff, blue = p & 0xff;
        CHECK(std::abs(red - wantRed) <= 24 && std::abs(green - wantGreen) <= 24 && blue <= 24,
              "LOD bias %s, %s: the sampled mip is r=%d g=%d b=%d (want r=%d g=%d)", label,
              samples == 0 ? "no supersampling" : samples == 2 ? "2x" : "4x", red, green, blue, wantRed, wantGreen);
    }
    g_device->SetPixelShader(nullptr);
    g_device->SetTexture(0, nullptr);
    if (shader != nullptr) shader->Release();
    texture->Release();
}

int main(int argc, char** argv) {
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
    // --ssaa=2 / --ssaa=4: the supersampling run (the parent starts it with PIRATES_D3D9METAL_SSAA=1), at 2 or 4 samples.
    int ssaa = argc > 1 && strncmp(argv[1], "--ssaa=", 7) == 0 ? atoi(argv[1] + 7) : 0;
    g_pp.MultiSampleType = ssaa == 2 ? D3DMULTISAMPLE_2_SAMPLES : D3DMULTISAMPLE_4_SAMPLES;
    HRESULT hr = g_d3d->CreateDevice(0, D3DDEVTYPE_HAL, (HWND)window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_pp, &g_device);
    if (FAILED(hr)) {
        std::printf("CreateDevice: %08x\n", (unsigned)hr);
        return 2;
    }
    g_device->CreateOffscreenPlainSurface(EDGE, EDGE, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &g_readback, nullptr);

    bool hard = argc > 1 && strcmp(argv[1], "--hard") == 0;
    if (ssaa != 0) {
        // Supersampling: no alpha-to-coverage, the alpha test discards per sample, so its cut is antialiased all the same
        // (the A2C checks' expectation, with the cut staying put); the texture LOD is biased.
        std::printf("supersampling %dx\n", ssaa);
        TestAlphaToCoverage(false);
        TestFlatAlpha();
        TestLodBias(ssaa);
        std::printf("%d checks, %d failures\n", g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    std::printf("caps\n");
    if (!hard) TestCaps();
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
    if (hard) {
        TestAlphaToCoverage(true);
        TestFlatAlpha();
        std::printf("%d checks, %d failures\n", g_checks, g_failures);
        return g_failures == 0 ? 0 : 1;
    }
    TestTriangle(true);
    TestStretchAndClear("4x");
    TestMultisampledTarget();
    TestAlphaToCoverage(false);
    TestFlatAlpha();
    TestLodBias(0);
    {
        std::printf("alpha test with PIRATES_D3D9METAL_A2C=0 (second process)\n");
        std::string command = std::string("PIRATES_D3D9METAL_A2C=0 '") + argv[0] + "' --hard";
        int status = std::system(command.c_str());
        CHECK(status == 0, "the --hard run failed: %d", status);
    }

    for (int n = 2; n <= 4; n += 2) {
        std::printf("supersampling %dx (second process)\n", n);
        std::string command = std::string("PIRATES_D3D9METAL_SSAA=1 '") + argv[0] + "' --ssaa=" + std::to_string(n);
        int status = std::system(command.c_str());
        CHECK(status == 0, "the --ssaa=%d run failed: %d", n, status);
    }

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
