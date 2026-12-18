#ifndef RENDER_RENDERER_H
#define RENDER_RENDERER_H

#include <NiAlphaAccumulator.h>
#include <NiColor.h>
#include <NiDX9Renderer.h>
#include <NiMain.h>
#include <NiSearchPath.h>
#include <NiShaderLibrary.h>
#include <NiStream.h>
#include <NiTPointerList.h>
#include <NiTexturePalette.h>
#include <d3d9.h>

#include "game/GameTypes.h"

class LandscapeRenderMode;
class SceneModelLoad;

// The engine set-up: the Direct3D 9 renderer, the stream every model and texture is loaded through (with the game's
// search path and texture palette), the background loads, the shader libraries.

// CreateRenderer's and LoadShaderLibrary's results.
enum eRendererResult {
    RR_OK = 0,
    RR_NO_RENDERER = 8,
    RR_NO_SHADER_LIBRARY = 10,
};

// The stream every model and texture is loaded through (g_pBackgroundStream). When a background load finishes it
// names the scene after the file and hands it to the load.
class GameStream : public NiStream {
public:
    virtual void BackgroundLoadOnExit();
};

// The stream's search path: the file in the referring file's folder, then the file's own name (which the asset
// indexes resolve).
class GameSearchPath : public NiSearchPath {
public:
    virtual bool GetNextSearchPath(char* path);
};

// The stream's texture palette: a source texture already loaded from the same file is used again; nothing is kept.
class GameTexturePalette : public NiTexturePalette {
public:
#ifdef PIRATES_MODERN
    // 1.2.2 declares the palette's lookup const; it is the same lookup.
    virtual NiTexture* GetTexture(const char* path, NiTexture* self) const;
#else
    virtual NiTexture* GetTexture(const char* path, NiTexture* self);
#endif
    virtual void SetTexture(const char* path, NiTexture* texture);
};

extern NiDX9RendererPtr g_spRenderer;
extern HWND g_hRenderWindow;           // the window CreateRenderer was given
extern NiAlphaAccumulatorPtr g_spAlphaSorter;  // the renderer's sorter
extern NiStream* g_pBackgroundStream;  // a GameStream
extern SceneModelLoad* g_pCurrentBackgroundLoad;  // the load the stream is working on
extern NiColor g_backgroundColor;
// LoadNif's thread id (a function-local static in the original, written out with its guard).
extern DWORD g_loadNifThreadId;
extern unsigned int g_loadNifThreadIdGuard;
// FreeLandscapeObjects frees this with the landscape render modes (terrain/LandscapeTypes.h), with operator delete
// and no destructor; nothing in the image sets it.
extern void* g_pUnusedLandscapeObject;

// The game's renderer interface (provisional name, after this unit): an empty object made on first use, whose
// members work on g_spRenderer. Get is inlined at most of its uses.
class Renderer {
public:
    static Renderer* Get() {
        if (ms_pInstance == NULL) {
            ms_pInstance = new Renderer;
        }
        return ms_pInstance;
    }
    // The backbuffer's size in pixels.
    int GetScreenWidth() const {
        return g_spRenderer->GetBackbufferWidth();
    }
    int GetScreenHeight() const {
        return g_spRenderer->GetBackbufferHeight();
    }
    // The renderer's Direct3D device, NULL before the renderer exists (GetD3DDevice).
    LPDIRECT3DDEVICE9 GetDevice() const;

    static Renderer* ms_pInstance;
};

bool OutputFAxisRemarksF(int level, const char* format, ...);
extern const char* g_fAxisRemarkGroup;  // "FAxis"

// Writes each loaded source texture's size (KB), dimensions and file to the debugger when print is set, and its
// count and total size in bytes to count and bytes (either may be NULL).
void ListSourceTextures(bool print, unsigned int* count, unsigned int* bytes);

// The engine's start: the renderer for the window (adopts renderer when it is not NULL), the stream, the background
// load list. fullscreen is 0 for a window, else 1 + the adapter to fill. RR_NO_RENDERER when there is no renderer.
int CreateRenderer(NiDX9Renderer* renderer, int fullscreen, HWND hWnd, int width, int height,
    bool lockableBackBuffer);
// Releases the renderer, the stream, the background loads and the engine. Returns 0.
int DestroyRenderer();
// Makes g_pBackgroundStream with its search path and texture palette.
void CreateBackgroundStream();
// The Direct3D device kind for adapter 0: hardware vertex processing when its caps have hardware transform and
// lighting, else software.
NiDX9Renderer::DeviceDesc ChooseDeviceDesc();
// Frees the landscape render modes and g_pUnusedLandscapeObject.
void FreeLandscapeObjects();

// The renderer's Direct3D device, NULL before the renderer exists.
inline LPDIRECT3DDEVICE9 GetD3DDevice() {
    if (g_spRenderer != NULL) {
        return NiStaticCast(NiDX9Renderer, NiRenderer::GetRenderer())->GetD3DDevice();
    }
    return NULL;
}
inline LPDIRECT3DDEVICE9 Renderer::GetDevice() const {
    return GetD3DDevice();
}
// The device's (else adapter 0's) vertex and pixel shader versions as major * 10 + minor; 0 and 0 while
// g_bDisableShadersActive is set.
void GetSupportedShaderVersions(unsigned int* vertexShaderVersion, unsigned int* pixelShaderVersion);
// Whether adapter 0 has vertex and pixel shaders, whatever g_bDisableShadersActive says.
bool AreShadersSupported();
// The shader factory's class creation callback: the two shader libraries the game links.
bool CreateShaderLibrary(const char* libName, NiRenderer* renderer, int directoryCount, char* directories[],
    bool report, NiShaderLibrary** library);
// Loads the shader library libName (.nl9) from libDir for the effect files in fxDir; RR_NO_SHADER_LIBRARY when it
// fails.
int LoadShaderLibrary(const char* libDir, const char* fxDir, const char* libName);

// Loads the .nif (finishing any background load first) and returns its top node, named after the path and
// updated, with no references; NULL when it does not load or its top object is not a NiNode.
NiNode* LoadNif(const char* path);
// Puts the load on the background list and starts the next one if the stream is idle; returns PollBackgroundLoads's (a macOS /seed= run only queues it; the next poll loads it).
unsigned int QueueBackgroundLoad(SceneModelLoad* load);
// Starts the next background load when the stream is idle; returns the number of loads not finished.
unsigned int PollBackgroundLoads();

// The texture of the file, from the stream's palette, or loaded with prefs (NULL: compressed without mipmaps for a
// .dds, else 32-bit with smooth alpha, without mipmaps) and put in the palette.
NiTexture* LoadTexture(const char* path, NiTexture::FormatPrefs* prefs);

// Sets g_backgroundColor and hands it to the renderer as the colour the frame is cleared to.
inline void SetBackgroundColor(NiColor color) {
    g_backgroundColor = color;
    g_spRenderer->SetBackgroundColor(g_backgroundColor);
}
// Sets the device's gamma ramp to value^(1 / gamma).
void SetGamma(float gamma);
// What a texturing property's FILTER_TRILERP draws with: linear minification and magnification, and linear mipmap
// filtering when on, none when off (Config.ini's TrilinearFiltering; g_bTrilinearFiltering keeps it). on in BL in the
// original.
void SetTrilinearFiltering(bool on);

#ifdef PIRATES_MODERN
// The Texture Filtering setting (Config.ini's [Modern] TextureFiltering, the Video Settings' selector), which takes
// over from the original's Trilinear Filtering switch. The values are the ini's: 2..16 are anisotropic minification
// at that level for the world's textures, on top of trilinear.
enum eTextureFiltering {
    TEXFILTER_Bilinear = 0,
    TEXFILTER_Trilinear = 1,
    TEXFILTER_Anisotropic2 = 2,
    TEXFILTER_Anisotropic4 = 4,
    TEXFILTER_Anisotropic8 = 8,
    TEXFILTER_Anisotropic16 = 16,
};
const int TEXTURE_FILTERING_CHOICES = 6;
extern const eTextureFiltering g_textureFilteringChoices[TEXTURE_FILTERING_CHOICES];
extern eTextureFiltering g_textureFiltering;
// One of the choices for an ini value; anything else is Anisotropic 16x.
eTextureFiltering ToTextureFiltering(int value);
// The setting's name as the options page shows it.
const char* GetTextureFilteringName(eTextureFiltering setting);
// The highest anisotropy the device offers for minification (0: none; 1 until the renderer exists).
unsigned int GetDeviceMaxAnisotropy();
// Applies the setting at once: FILTER_TRILERP's mip filter (POINT for Bilinear, else LINEAR; g_bTrilinearFiltering
// follows, for the original's TrilinearFiltering key) and the world draws' anisotropy (DrawScene's
// BeginWorldTextureFiltering). Needs the renderer: the engine's InitializeDeviceCaps fills the filter table when the
// renderer is made, over what LoadConfigFile set.
void SetTextureFiltering(eTextureFiltering setting);
// The Antialiasing setting (Config.ini's [Modern] Antialiasing and Supersampling, the Video Settings' selector): the
// back buffer's samples a pixel, 0 (off), 2, 4 or 8, and whether every sample is shaded (supersampling) or only the
// edges gain (multisampling). Supersampling is DXVK's d3d9.forceSampleRateShading, so only where the game draws
// through DXVK (on the Mac, libd3d9metal's PIRATES_D3D9METAL_SSAA), and from the next start: both read it when
// Direct3D is made.
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS) || defined(_WIN64)
#define PIRATES_SUPERSAMPLING 1
#endif
struct AntialiasingChoice {
    int samples;
    bool supersampling;
    const char* name;
};
#ifdef PIRATES_SUPERSAMPLING
const int ANTIALIASING_CHOICES = 7;
#else
const int ANTIALIASING_CHOICES = 4;
#endif
extern const AntialiasingChoice g_antialiasingChoices[ANTIALIASING_CHOICES];
extern int g_antialiasing;
extern bool g_bSupersampling;
// One of the choices for an ini value; anything else is 4.
int ToAntialiasing(int value);
// The setting's name as the options page shows it.
const char* GetAntialiasingName();
// Whether the device has this many samples a pixel for the back buffer and its depth buffer.
bool IsAntialiasingSupported(int samples);
// The sample count at once (a device reset), supersampling from the next start (on the Mac only turning it on or off);
// true if the choice needs that start.
bool SetAntialiasing(const AntialiasingChoice& choice);
// Tells DXVK (on the Mac: libd3d9metal, through PIRATES_D3D9METAL_SSAA) about g_bSupersampling, before the first
// Direct3DCreate9.
void ApplySupersampling();
// Around the world part of a frame (render/FrameRender's DrawScene): the anisotropy is applied to the world's
// textures only, not to the HUD, text, backdrops or the render-target passes outside it.
void BeginWorldTextureFiltering();
void EndWorldTextureFiltering();
#endif

// AttachShaderTree and DetachShaderTree (render/ShaderChoice's callers' names) are in render/SceneGraph.h.

#endif
