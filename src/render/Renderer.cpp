#include "render/Renderer.h"

// The two shader libraries are linked statically, as in the original; their headers declare the loaders only then.
#define _LIB
#include <NSBShaderLib.h>
#include <NiD3DXEffectShaderLib.h>
#undef _LIB

#include <math.h>
#if defined(PIRATES_MACOS)
#include <atomic>
#endif
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <NiD3DShaderProgramFactory.h>
#ifdef PIRATES_MODERN
#include <NiD3DTextureStage.h>
#endif
#include <NiDevImageConverter.h>
#include <NiFilename.h>
#include <NiImageConverter.h>
#include <NiShaderFactory.h>
#include <NiSourceTexture.h>
#include <NiStaticDataManager.h>

#include "core/AssetIndex.h"
#include "core/BackgroundLoader.h"
#include "core/Remarks.h"
#include "game/GameGlobals.h"
#include "platform/WinMain.h"
#if defined(PIRATES_MACOS)
#include "platform/SdlHost.h"
#endif
#include "render/EngineExtras.h"
#include "render/FAnimation.h"
#include "core/Profiler.h"
#include "render/FEntity.h"
#ifdef PIRATES_MODERN
#include "render/FramePacing.h"
#endif
#include "render/SceneModel.h"
#include "terrain/FLandscape.h"
#include "terrain/FLandscapeCells.h"
#include "ui/FFont.h"

NiDX9RendererPtr g_spRenderer;
NiAlphaAccumulatorPtr g_spAlphaSorter;
HWND g_hRenderWindow;
NiStream* g_pBackgroundStream;
SceneModelLoad* g_pCurrentBackgroundLoad;
NiTPointerList<SceneModelLoad*>* g_pSceneModelLoads;
NiColor g_backgroundColor;
DWORD g_loadNifThreadId;
unsigned int g_loadNifThreadIdGuard;
void* g_pUnusedLandscapeObject;
Renderer* Renderer::ms_pInstance;
const char* g_fAxisRemarkGroup = "FAxis";
// Registered when the program starts, as the original's static initialiser does (the id is not used).
static const char* s_fAxisRemarkGroupId = RegisterRemarkGroup(g_fAxisRemarkGroup);

// The renderer's background colour until the game sets its own.
static const float s_initialBackgroundRed = 0.05f;
static const float s_initialBackgroundGreen = 0.05f;
static const float s_initialBackgroundBlue = 0.25f;
// Back buffers the device gets.
static const unsigned int s_backBufferCount = 2;
// Adapter 0's device ids (PCI vendor 0x8086) that get software vertex processing like any adapter without hardware
// transform and lighting: Intel's integrated graphics of the time.
#define INTEL_VENDOR_ID 0x8086

void SetTrilinearFiltering(bool on) {
    NiDX9Renderer::FilterSettings settings = NiDX9Renderer::GetD3DFilterMode(NiTexturingProperty::FILTER_TRILERP);
    settings.m_eMin = D3DTEXF_LINEAR;
    settings.m_eMag = D3DTEXF_LINEAR;
    settings.m_eMip = on ? D3DTEXF_LINEAR : D3DTEXF_NONE;
    SetD3DFilterMode(NiTexturingProperty::FILTER_TRILERP, settings);
    g_bTrilinearFiltering = on;
}

#ifdef PIRATES_MODERN
const eTextureFiltering g_textureFilteringChoices[TEXTURE_FILTERING_CHOICES] = {
    TEXFILTER_Bilinear,     TEXFILTER_Trilinear,     TEXFILTER_Anisotropic2,
    TEXFILTER_Anisotropic4, TEXFILTER_Anisotropic8, TEXFILTER_Anisotropic16,
};
eTextureFiltering g_textureFiltering = TEXFILTER_Anisotropic16;

const AntialiasingChoice g_antialiasingChoices[ANTIALIASING_CHOICES] = {
    {0, false, "Off"},
    {2, false, "MSAA 2x"},
    {4, false, "MSAA 4x"},
    {8, false, "MSAA 8x"},
#ifdef PIRATES_SUPERSAMPLING
    {2, true, "Supersampling 2x"},
    {4, true, "Supersampling 4x"},
    {8, true, "Supersampling 8x"},
#endif
};
int g_antialiasing = 4;
bool g_bSupersampling = false;
static int s_supersamplingStarted = 0;  // the samples supersampled since the start, whose texture detail DXVK keeps

int ToAntialiasing(int value) {
    return value == 0 || value == 2 || value == 8 ? value : 4;
}

const char* GetAntialiasingName() {
    for (int i = 0; i < ANTIALIASING_CHOICES; i++) {
        const AntialiasingChoice& choice = g_antialiasingChoices[i];
        if (choice.samples == g_antialiasing && (choice.samples == 0 || choice.supersampling == g_bSupersampling)) {
            return choice.name;
        }
    }
    return g_antialiasingChoices[0].name;
}

bool IsAntialiasingSupported(int samples) {
    LPDIRECT3DDEVICE9 device = GetD3DDevice();
    IDirect3D9* d3d = NULL;
    D3DDEVICE_CREATION_PARAMETERS created;
    if (samples == 0) {
        return true;
    }
    if (device == NULL || FAILED(device->GetCreationParameters(&created)) || FAILED(device->GetDirect3D(&d3d))) {
        return false;
    }
    // The formats CreateRenderer asks for.
    D3DMULTISAMPLE_TYPE type = (D3DMULTISAMPLE_TYPE)samples;
    bool supported = SUCCEEDED(d3d->CheckDeviceMultiSampleType(created.AdapterOrdinal, created.DeviceType,
                                                               D3DFMT_X8R8G8B8, TRUE, type, NULL))
                     && SUCCEEDED(d3d->CheckDeviceMultiSampleType(created.AdapterOrdinal, created.DeviceType,
                                                                  D3DFMT_D24S8, TRUE, type, NULL));
    d3d->Release();
    return supported;
}

bool SetAntialiasing(const AntialiasingChoice& choice) {
    if (choice.samples != g_antialiasing && g_spRenderer != NULL) {
        g_spRenderer->SetMultisampling(choice.samples);
    }
    g_antialiasing = choice.samples;
    g_bSupersampling = choice.supersampling;
#if defined(PIRATES_MACOS)
    // libd3d9metal reads PIRATES_D3D9METAL_SSAA once (ApplySupersampling), but works out the per-sample variant and the
    // texture bias for every pass: 2x to 4x and back is live, only supersampling on or off needs a start.
    return (g_bSupersampling && g_antialiasing != 0) != (s_supersamplingStarted != 0);
#else
    return (g_bSupersampling ? g_antialiasing : 0) != s_supersamplingStarted;
#endif
}

void ApplySupersampling() {
#ifdef PIRATES_SUPERSAMPLING
    s_supersamplingStarted = g_bSupersampling ? g_antialiasing : 0;
    if (s_supersamplingStarted == 0) {
        return;
    }
#if defined(PIRATES_MACOS)
    // libd3d9metal reads PIRATES_D3D9METAL_SSAA once, when it first needs it (the device or a shader, after this), and
    // sets the texture bias itself. A value the player has already set there rules over Config.ini.
    if (getenv("PIRATES_D3D9METAL_SSAA") == NULL) {
        setenv("PIRATES_D3D9METAL_SSAA", "1", 1);
    }
    return;
#else
    // The textures' detail goes by the pixel, not the sample: the bias asks for what a screen of that many more pixels
    // would (half a mipmap level for each doubling).
    const char* bias = g_antialiasing == 8 ? "-1.5" : g_antialiasing == 4 ? "-1.0" : "-0.5";
    char s_option[96];
    sprintf(s_option, "d3d9.forceSampleRateShading = True;d3d9.samplerLodBias = %s", bias);
    // Added to what the player has set there, if anything.
    char config[1024];
#if defined(PIRATES_LINUX)
    const char* own = getenv("DXVK_CONFIG");
    snprintf(config, sizeof(config), "%s%s%s", own != NULL ? own : "", own != NULL ? ";" : "", s_option);
    setenv("DXVK_CONFIG", config, 1);
#else
    char own[900];
    DWORD length = GetEnvironmentVariableA("DXVK_CONFIG", own, sizeof(own));
    if (length == 0 || length >= sizeof(own)) {
        own[0] = '\0';
    }
    _snprintf_s(config, _TRUNCATE, "%s%s%s", own, own[0] != '\0' ? ";" : "", s_option);
    SetEnvironmentVariableA("DXVK_CONFIG", config);
#endif
#endif
#endif
}

eTextureFiltering ToTextureFiltering(int value) {
    for (int i = 0; i < TEXTURE_FILTERING_CHOICES; i++) {
        if (g_textureFilteringChoices[i] == value) {
            return g_textureFilteringChoices[i];
        }
    }
    return TEXFILTER_Anisotropic16;
}

const char* GetTextureFilteringName(eTextureFiltering setting) {
    switch (setting) {
    case TEXFILTER_Bilinear:
        return "Bilinear";
    case TEXFILTER_Trilinear:
        return "Trilinear";
    case TEXFILTER_Anisotropic2:
        return "Anisotropic 2x";
    case TEXFILTER_Anisotropic4:
        return "Anisotropic 4x";
    case TEXFILTER_Anisotropic8:
        return "Anisotropic 8x";
    case TEXFILTER_Anisotropic16:
        return "Anisotropic 16x";
    }
    return "";
}

unsigned int GetDeviceMaxAnisotropy() {
    if (g_spRenderer == NULL) {
        return 1;
    }
    const D3DCAPS9* caps = g_spRenderer->GetDeviceCaps();
    if ((caps->TextureFilterCaps & D3DPTFILTERCAPS_MINFANISOTROPIC) == 0) {
        return 0;
    }
    return caps->MaxAnisotropy;
}

void SetTextureFiltering(eTextureFiltering setting) {
    g_textureFiltering = setting;
    // Bilinear is the usual sense, one mip level per pixel; the original's switch would have turned the mipmaps off
    // altogether (SetTrilinearFiltering), but never took effect: InitializeDeviceCaps overwrote it.
    NiDX9Renderer::FilterSettings settings = NiDX9Renderer::GetD3DFilterMode(NiTexturingProperty::FILTER_TRILERP);
    settings.m_eMin = D3DTEXF_LINEAR;
    settings.m_eMag = D3DTEXF_LINEAR;
    settings.m_eMip = setting == TEXFILTER_Bilinear ? D3DTEXF_POINT : D3DTEXF_LINEAR;
    SetD3DFilterMode(NiTexturingProperty::FILTER_TRILERP, settings);
    g_bTrilinearFiltering = setting != TEXFILTER_Bilinear;
}

void BeginWorldTextureFiltering() {
    NiD3DTextureStage::SetWorldAnisotropy(g_textureFiltering >= TEXFILTER_Anisotropic2 ? g_textureFiltering : 0);
}

void EndWorldTextureFiltering() {
    NiD3DTextureStage::SetWorldAnisotropy(0);
}
#endif

bool OutputFAxisRemarksF(int level, const char* format, ...) {
    if (!g_bOutputRemarks || (level != RL_Always && g_remarkLevels == 0)) {
        return false;
    }
    va_list args;
    va_start(args, format);
    return OutputRemarksVF(g_fAxisRemarkGroup, level, format, args);
}

#ifdef PIRATES_MODERN
NiTexture* GameTexturePalette::GetTexture(const char* path, NiTexture* self) const {
#else
NiTexture* GameTexturePalette::GetTexture(const char* path, NiTexture* self) {
#endif
    NiTexture::LockTextureList();
    for (NiTexture* texture = NiTexture::GetListTail(); texture != NULL; texture = texture->GetListPrev()) {
        if (texture != self && texture != NULL && NiIsKindOf(NiSourceTexture, texture)) {
            const char* filename = NiStaticCast(NiSourceTexture, texture)->GetFilename();
            if (filename != NULL && _stricmp(filename, path) == 0) {
                NiTexture::UnlockTextureList();
                return texture;
            }
        }
    }
    NiTexture::UnlockTextureList();
    return NULL;
}

void GameTexturePalette::SetTexture(const char* path, NiTexture* texture) {
}

void ListSourceTextures(bool print, unsigned int* count, unsigned int* bytes) {
    unsigned int textureCount = 0;
    unsigned int totalSize = 0;
    NiTexture::LockTextureList();
    for (NiTexture* texture = NiTexture::GetListHead(); texture != NULL; texture = texture->GetListNext()) {
        if (!NiIsKindOf(NiSourceTexture, texture)) {
            continue;
        }
        const char* filename = NiStaticCast(NiSourceTexture, texture)->GetFilename();
        unsigned int width = texture->GetWidth();
        unsigned int height = texture->GetHeight();
        unsigned int size;
        if (texture->GetRendererData() != NULL) {
            size = GetFormattedSize(texture->GetRendererData());
        } else {
            NiSourceTexture* source = NiDynamicCast(NiSourceTexture, texture);
            if (source == NULL) {
                size = 0;
            } else if (source->GetSourcePixelData() == NULL) {
                size = 0;
            } else {
                size = source->GetSourcePixelData()->GetTotalSizeInBytes();
            }
        }
        if (print) {
            OutputDebugStringF("%5dKb (%3dx%3d) - %s\n", (size + 1023) >> 10, width, height,
                filename != NULL ? filename : "<NoName>");
        }
        totalSize += size;
        textureCount++;
    }
    NiTexture::UnlockTextureList();
    if (count != NULL) {
        *count = textureCount;
    }
    if (bytes != NULL) {
        *bytes = totalSize;
    }
}

bool GameSearchPath::GetNextSearchPath(char* path) {
    NiFilename filename(m_acFilePath);
    switch (m_uiNextPath) {
        case 0:
            filename.SetDrive("");
            filename.SetDir(m_acReferencePath);
            filename.SetPlatformSubDir("");
            break;
        case 1:
            filename.SetDrive("");
            filename.SetDir("");
            break;
        default:
            return false;
    }
    filename.GetFullPath(path);
    m_uiNextPath++;
    return true;
}

int DestroyRenderer() {
    g_pBackgroundStream->BackgroundLoadFinish();
    g_spAlphaSorter = NULL;
    g_spRenderer = NULL;
    delete g_pBackgroundStream;
    while (g_pSceneModelLoads->GetSize() != 0) {
        SceneModelLoad* load = g_pSceneModelLoads->RemoveHead();
        load->DiscardModel();
        delete load;
    }
    delete g_pSceneModelLoads;
    g_spSelectionCursor = NULL;
    FAnimation::ReleaseCaches();
    FMesh::ReleaseAll();
    ShutdownLandscapes();
    DestroyLandscapeCellGlobals();
    FreeLandscapeObjects();
    Profiler::Get();
    Profiler::Destroy();
    delete Renderer::ms_pInstance;
    NiStaticDataManager::Shutdown();
    return 0;
}

void CreateBackgroundStream() {
    g_pBackgroundStream = new GameStream;
    g_pBackgroundStream->SetSearchPath(new GameSearchPath);
    g_pBackgroundStream->SetTexturePalette(new GameTexturePalette);
}

#ifdef PIRATES_MODERN
// The Direct3D adapter whose output is the game's monitor (Config.ini's Monitor: platform/Application.h's
// GetGameMonitor), in every window mode: the device, and so the options page's mode list (BuildModeList), are that
// monitor's. Adapter 0 with a single monitor, or when no adapter shows it.
static unsigned int FindGameMonitorAdapter() {
    HMONITOR monitors[MONITOR_LIST_CAPACITY];
    if (GetMonitorList(monitors, MONITOR_LIST_CAPACITY) <= 1) {
        return 0;
    }
    HMONITOR monitor = GetGameMonitor();
    unsigned int found = 0;
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (d3d != NULL) {
        for (unsigned int i = 0; i < d3d->GetAdapterCount(); i++) {
            if (d3d->GetAdapterMonitor(i) == monitor) {
                found = i;
                break;
            }
        }
        d3d->Release();
    }
    OutputFAxisRemarksF(RL_Info, "Monitor %d: Direct3D adapter %u", g_monitor, found);
    return found;
}
#endif

#if defined(PIRATES_MACOS) && defined(PIRATES_MODERN)
// The Metal device has no 8x (Apple GPUs stop at 4x), and the engine makes the back buffer without multisampling when it
// is asked for a count the device lacks. A Config.ini from another machine can say 8: the row would then show "8x" while
// the game ran unsmoothed. So the highest supported count at or below the setting is taken before the device is made
// (the same formats as IsAntialiasingSupported). Only on the Mac: on Windows and Linux the choice goes to Direct3D as it
// is. Config.ini keeps its value only until the game next writes the file (any WriteConfigFile: closing the options or
// pause menu, a window resize, the first-start benchmark), which writes the clamped value.
static void ClampAntialiasingToDevice(unsigned int adapter) {
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (d3d == NULL) {
        return;
    }
    while (g_antialiasing != 0) {
        D3DMULTISAMPLE_TYPE type = (D3DMULTISAMPLE_TYPE)g_antialiasing;
        if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, type, NULL))
            && SUCCEEDED(d3d->CheckDeviceMultiSampleType(adapter, D3DDEVTYPE_HAL, D3DFMT_D24S8, TRUE, type, NULL))) {
            break;
        }
        g_antialiasing = g_antialiasing == 2 ? 0 : g_antialiasing / 2;
    }
    if (s_supersamplingStarted != 0) {
        s_supersamplingStarted = g_antialiasing;   // ApplySupersampling ran with the setting as read
    }
    d3d->Release();
}
#endif

int CreateRenderer(NiDX9Renderer* renderer, int fullscreen, HWND hWnd, int width, int height,
    bool lockableBackBuffer) {
    NiStaticDataManager::Init();
    QueryPerformanceFrequency(&g_rendererCounterFrequency);
    QueryPerformanceCounter(&g_rendererStartCounter);
    NiObjectNET::SetCopyType(NiObjectNET::COPY_EXACT);
    NiImageConverter::SetImageConverter(new NiDevImageConverter);
    g_pSceneModelLoads = new NiTPointerList<SceneModelLoad*>;
    CreateBackgroundStream();
    if (renderer != NULL) {
        g_spRenderer = renderer;
    } else {
#ifdef PIRATES_MODERN
        unsigned int adapter = FindGameMonitorAdapter();
#else
        unsigned int adapter = 0;
        if (fullscreen != 0) {
            adapter = fullscreen - 1;
        }
#endif
#if defined(PIRATES_MACOS) && defined(PIRATES_MODERN)
        ClampAntialiasingToDevice(adapter);
#endif
        unsigned int flags = NiDX9Renderer::USE_STENCIL | NiDX9Renderer::USE_MULTITHREADED;
        if (fullscreen != 0) {
            flags = NiDX9Renderer::USE_FULLSCREEN | NiDX9Renderer::USE_STENCIL | NiDX9Renderer::USE_MULTITHREADED;
        }
        g_spRenderer = NiDX9Renderer::Create(width, height, (NiDX9Renderer::FlagType)flags, hWnd, hWnd, adapter,
            ChooseDeviceDesc(), NiDX9Renderer::FBFMT_X8R8G8B8, NiDX9Renderer::DSFMT_D24S8,
#ifdef PIRATES_MODERN
            // Config.ini's [Modern] VSync (render/FramePacing.h); the port keeps ONE for a window too.
            g_bVsync ? NiDX9Renderer::PRESENT_INTERVAL_ONE : NiDX9Renderer::PRESENT_INTERVAL_IMMEDIATE,
#else
            NiDX9Renderer::PRESENT_INTERVAL_ONE,
#endif
            NiDX9Renderer::SWAPEFFECT_DISCARD,
#ifdef PIRATES_MODERN
            // A multisampled back buffer cannot be lockable; FBMODE_MULTISAMPLES_n is n.
            g_antialiasing != 0 ? (NiDX9Renderer::FramebufferMode)g_antialiasing
                                : (NiDX9Renderer::FramebufferMode)(lockableBackBuffer != 0), s_backBufferCount,
#else
            (NiDX9Renderer::FramebufferMode)(lockableBackBuffer != 0), s_backBufferCount,
#endif
            NiDX9Renderer::REFRESHRATE_DEFAULT);
    }
    if (g_spRenderer == NULL) {
        return RR_NO_RENDERER;
    }
    g_spRenderer->SetBackgroundColor(
        NiColorA(s_initialBackgroundRed, s_initialBackgroundGreen, s_initialBackgroundBlue, 0.0f));
    g_pMeshGeometryGroup = NiGeometryGroupManager::GetManager()->CreateGroup(NiGeometryGroupManager::STATIC);
    g_spAlphaSorter = new NiAlphaAccumulator;
    g_spRenderer->SetSorter(g_spAlphaSorter);
    g_hRenderWindow = hWnd;
    InitLandscapes();
    return RR_OK;
}

void GetSupportedShaderVersions(unsigned int* vertexShaderVersion, unsigned int* pixelShaderVersion) {
    D3DCAPS9 caps;
    if (g_bDisableShadersActive) {
        *vertexShaderVersion = 0;
        *pixelShaderVersion = 0;
        return;
    }
    LPDIRECT3DDEVICE9 device = GetD3DDevice();
    if (device != NULL && device->GetDeviceCaps(&caps) == D3D_OK) {
        *vertexShaderVersion =
            (caps.VertexShaderVersion & 0xff) + ((caps.VertexShaderVersion >> 8) & 0xff) * 10;
        *pixelShaderVersion = (caps.PixelShaderVersion & 0xff) + ((caps.PixelShaderVersion >> 8) & 0xff) * 10;
        return;
    }
    *vertexShaderVersion = 0;
    *pixelShaderVersion = 0;
#ifdef PIRATES_MODERN
    // The original loads d3d9.dll for a throwaway Direct3D object. The modern build imports it statically (the
    // engine too), from d3d9x64.dll beside the exe (DXVK, renamed: third_party/d3d9x64), and this asks the same one.
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (d3d != NULL) {
        d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
        *vertexShaderVersion = (caps.VertexShaderVersion & 0xff) + ((caps.VertexShaderVersion >> 8) & 0xff) * 10;
        *pixelShaderVersion = (caps.PixelShaderVersion & 0xff) + ((caps.PixelShaderVersion >> 8) & 0xff) * 10;
        d3d->Release();  // the PIRATES_BUGFIX below; the modern build defines both
    }
#else
    HMODULE d3dLibrary = LoadLibraryA("D3D9.dll");
    if (d3dLibrary == NULL) {
        return;
    }
    typedef IDirect3D9* (WINAPI* Direct3DCreate9Function)(UINT sdkVersion);
    Direct3DCreate9Function create = (Direct3DCreate9Function)GetProcAddress(d3dLibrary, "Direct3DCreate9");
    if (create != NULL) {
        IDirect3D9* d3d = create(D3D_SDK_VERSION);
        if (d3d != NULL) {
            d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
            *vertexShaderVersion =
                (caps.VertexShaderVersion & 0xff) + ((caps.VertexShaderVersion >> 8) & 0xff) * 10;
            *pixelShaderVersion =
                (caps.PixelShaderVersion & 0xff) + ((caps.PixelShaderVersion >> 8) & 0xff) * 10;
#ifdef PIRATES_BUGFIX
            // The Direct3D object was never released, and the library it came from is freed under it.
            d3d->Release();
#endif
            FreeLibrary(d3dLibrary);
            return;
        }
        *pixelShaderVersion = 0;
        *vertexShaderVersion = 0;
    }
    FreeLibrary(d3dLibrary);
#endif
}

bool AreShadersSupported() {
    char saved = g_bDisableShadersActive;
    g_bDisableShadersActive = 0;
    unsigned int vertexShaderVersion;
    unsigned int pixelShaderVersion;
    GetSupportedShaderVersions(&vertexShaderVersion, &pixelShaderVersion);
    g_bDisableShadersActive = saved;
    if (vertexShaderVersion > 0 && pixelShaderVersion > 0) {
        return true;
    }
    return false;
}

bool CreateShaderLibrary(const char* libName, NiRenderer* renderer, int directoryCount, char* directories[],
    bool report, NiShaderLibrary** library) {
    if (strstr(libName, "NiD3DXEffectShaderLib") != NULL) {
        return NiD3DXEffectShaderLib_LoadShaderLibrary(renderer, directoryCount, directories, report, library);
    }
    if (strstr(libName, "NSBShaderLib") != NULL) {
        return NSBShaderLib_LoadShaderLibrary(renderer, directoryCount, directories, report, library);
    }
    return false;
}

int LoadShaderLibrary(const char* libDir, const char* fxDir, const char* libName) {
    NiD3DShaderProgramFactory::SetProgramDirectory(fxDir);
    if (!NiShaderFactory::RegisterClassCreationCallback(CreateShaderLibrary)) {
        return RR_NO_SHADER_LIBRARY;
    }
    char path[MAX_PATH];
    strcpy(path, libDir);
    if (path[strlen(path) - 1] != '\\' && path[strlen(path) - 1] != '/') {
        strcat(path, "\\");
    }
    strcat(path, libName);
    char* directory = _strdup(fxDir);
    if (NiShaderFactory::LoadAndRegisterShaderLibrary(path, 1, &directory, true)) {
        if (directory != NULL) {
            free(directory);
        }
        return RR_OK;
    }
    if (directory != NULL) {
        free(directory);
    }
    return RR_NO_SHADER_LIBRARY;
}

NiNode* LoadNif(const char* path) {
    if ((g_loadNifThreadIdGuard & 1) == 0) {
        g_loadNifThreadIdGuard |= 1;
        g_loadNifThreadId = GetCurrentThreadId();
    }
    if (path == NULL) {
        return NULL;
    }
    NiNode* node = NULL;
    g_pBackgroundStream->BackgroundLoadFinish();
    g_pBackgroundStream->Load(path);
    if (g_pBackgroundStream->GetObjectCount() > 0) {
        node = NiDynamicCast(NiNode, g_pBackgroundStream->GetObjectAt(0));
        if (node != NULL) {
            node->SetName(path);
            node->UpdateProperties();
            node->UpdateEffects();
            node->Update(0.0f, true);
            node->IncRefCount();
            g_pBackgroundStream->RemoveAllObjects();
            DropReferenceKeepObject(node);
            PollBackgroundLoads();
            return node;
        }
        OutputFAxisRemarksF(RL_Always, "Scene %s top-level object is not a NiNode", path);
        PollBackgroundLoads();
        return node;
    }
    OutputFAxisRemarksF(RL_Always, "Error loading scene %s", path);
    PollBackgroundLoads();
    return node;
}

unsigned int QueueBackgroundLoad(SceneModelLoad* load) {
    g_pSceneModelLoads->AddTail(load);
#if defined(PIRATES_MACOS)
    if (SimClockEnabled()) {
        // A /seed= run does not complete the load inside the call: the caller (SceneModel's constructor) has still to
        // set the flags the load applies when it ends (SMF_NO_SORTER in HudDraw). The next poll takes all of them.
        return g_pSceneModelLoads->GetSize() + (g_pCurrentBackgroundLoad != NULL);
    }
#endif
    return PollBackgroundLoads();
}

void GameStream::BackgroundLoadOnExit() {
    NiObject* object = g_pBackgroundStream->GetObjectAt(0);
    NiNode* node = NULL;
    if (object != NULL) {
        node = NiDynamicCast(NiNode, object);
        if (node != NULL) {
            node->SetName(g_pCurrentBackgroundLoad->m_spPath->m_pcName);
            node->UpdateProperties();
            node->UpdateEffects();
            node->Update(0.0f, true);
            node->IncRefCount();
            g_pBackgroundStream->RemoveAllObjects();
            DropReferenceKeepObject(node);
        }
    }
    g_pCurrentBackgroundLoad->m_pScene = node;
    g_pCurrentBackgroundLoad->m_pfnLoaded(g_pCurrentBackgroundLoad);
    g_pCurrentBackgroundLoad = NULL;
}

unsigned int PollBackgroundLoads() {
#if defined(PIRATES_MACOS)
    // A /seed= run loads every queued model here and now, so the frame a model appears on does not depend on how fast
    // the loading thread was (it ran for however many frames the game's thread went on and slept for: each sleep a
    // step of the simulated clock). The load still runs on a thread of its own, with that thread's random stream.
    static std::atomic<bool> s_loading;  // the loading thread's own calls (LoadNif from a callback) must not wait for it
    if (SimClockEnabled() && !s_loading) {
        s_loading = true;
        while (g_pSceneModelLoads->GetSize() > 0 || g_pCurrentBackgroundLoad != NULL) {
            if (g_pCurrentBackgroundLoad == NULL) {
                g_pCurrentBackgroundLoad = g_pSceneModelLoads->RemoveHead();
                g_pBackgroundStream->BackgroundLoadBegin(g_pCurrentBackgroundLoad->m_spPath->m_pcName);
            }
            g_pBackgroundStream->BackgroundLoadFinish();
        }
        s_loading = false;
        return 0;
    }
#endif
    if (g_pCurrentBackgroundLoad == NULL && g_pSceneModelLoads->GetSize() > 0 &&
        g_pBackgroundStream->BackgroundLoadPoll(NULL) == NiStream::IDLE) {
        g_pCurrentBackgroundLoad = g_pSceneModelLoads->RemoveHead();
        g_pBackgroundStream->BackgroundLoadBegin(g_pCurrentBackgroundLoad->m_spPath->m_pcName);
    }
    return g_pSceneModelLoads->GetSize() + (g_pCurrentBackgroundLoad != NULL);
}

NiTexture* LoadTexture(const char* path, NiTexture::FormatPrefs* prefs) {
    NiTexture* texture = g_pBackgroundStream->GetTexturePalette()->GetTexture(path, NULL);
    if (texture != NULL) {
        return texture;
    }
    NiTexture::FormatPrefs formatPrefs;
    if (prefs != NULL) {
        formatPrefs = *prefs;
    } else if (_stricmp(path + strlen(path) - 4, ".dds") == 0) {
        formatPrefs.m_ePixelLayout = NiTexture::FormatPrefs::COMPRESSED;
        formatPrefs.m_eMipMapped = NiTexture::FormatPrefs::NO;
        formatPrefs.m_eAlphaFmt = NiTexture::FormatPrefs::ALPHA_DEFAULT;
#ifdef PIRATES_MODERN
        // A texture served from the High Res Assets folder is several times denser than the original this was
        // chosen for: with no chain, minifying it to a figure or a ship on screen would alias.
        if (IsHighResAsset(path)) {
            formatPrefs.m_eMipMapped = NiTexture::FormatPrefs::YES;
        }
#endif
    } else {
        formatPrefs.m_ePixelLayout = NiTexture::FormatPrefs::TRUE_COLOR_32;
        formatPrefs.m_eMipMapped = NiTexture::FormatPrefs::NO;
        formatPrefs.m_eAlphaFmt = NiTexture::FormatPrefs::SMOOTH;
    }
    texture = NiSourceTexture::Create(path, formatPrefs);
    g_pBackgroundStream->GetTexturePalette()->SetTexture(path, texture);
    return texture;
}

void SetGamma(float gamma) {
#ifdef PIRATES_MODERN
    // A gamma ramp is the display's, which only a full-screen device owns: on a windowed device the system's d3d9
    // ignores it. The options page disables the slider outside exclusive mode, and the setting is kept for it.
    if (g_windowMode != WMODE_Exclusive) {
        return;
    }
#endif
    D3DGAMMARAMP ramp;
    float exponent = 1.0f / gamma;
    for (unsigned int i = 0; i < 256; i++) {
        WORD value = (WORD)(pow((double)(i * (1.0f / 255.0f)), (double)exponent) * 65535.0f);
        ramp.red[i] = ramp.green[i] = ramp.blue[i] = value;
    }
    GetD3DDevice()->SetGammaRamp(0, D3DSGR_CALIBRATE, &ramp);
}

NiDX9Renderer::DeviceDesc ChooseDeviceDesc() {
    D3DCAPS9 caps;
    D3DADAPTER_IDENTIFIER9 identifier;
#ifdef PIRATES_MODERN
    // Direct3D 9 is a static import in the modern build (d3d9x64.dll on x64): no load and no free
    // (GetSupportedShaderVersions).
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
#else
    HMODULE d3dLibrary = LoadLibraryA("D3D9.DLL");
    typedef IDirect3D9* (WINAPI* Direct3DCreate9Function)(UINT sdkVersion);
    Direct3DCreate9Function create = (Direct3DCreate9Function)GetProcAddress(d3dLibrary, "Direct3DCreate9");
    IDirect3D9* d3d = create(D3D_SDK_VERSION);
#endif
#ifdef PIRATES_BUGFIX
    if (d3d == NULL) {
#ifndef PIRATES_MODERN
        FreeLibrary(d3dLibrary);
#endif
        return NiDX9Renderer::DEVDESC_HAL_SWVERTEX;
    }
#endif
    if (d3d->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps) != D3D_OK) {
        d3d->Release();
#ifndef PIRATES_MODERN
        FreeLibrary(d3dLibrary);
#endif
        return NiDX9Renderer::DEVDESC_HAL_SWVERTEX;
    }
    if (caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) {
        d3d->Release();
#ifndef PIRATES_MODERN
        FreeLibrary(d3dLibrary);
#endif
        return NiDX9Renderer::DEVDESC_HAL_HWVERTEX;
    }
    if (d3d->GetAdapterIdentifier(D3DADAPTER_DEFAULT, 0, &identifier) == D3D_OK) {
        if (identifier.VendorId == INTEL_VENDOR_ID &&
            (identifier.DeviceId == 0x2582 || identifier.DeviceId == 0x2782 || identifier.DeviceId == 0x2572 ||
                identifier.DeviceId == 0x3582 || identifier.DeviceId == 0x2562 || identifier.DeviceId == 0x3577)) {
            d3d->Release();
#ifndef PIRATES_MODERN
            FreeLibrary(d3dLibrary);
#endif
            return NiDX9Renderer::DEVDESC_HAL_SWVERTEX;
        }
        d3d->Release();
    } else {
        d3d->Release();
    }
#ifndef PIRATES_MODERN
    FreeLibrary(d3dLibrary);
#endif
    return NiDX9Renderer::DEVDESC_HAL_SWVERTEX;
}

void FreeLandscapeObjects() {
    if (g_pFixedFunctionRenderMode != NULL) {
        operator delete(g_pFixedFunctionRenderMode);
        g_pFixedFunctionRenderMode = NULL;
    }
    if (g_pVertexChannelRenderMode != NULL) {
        operator delete(g_pVertexChannelRenderMode);
        g_pVertexChannelRenderMode = NULL;
    }
    if (g_pShaderRenderMode != NULL) {
        operator delete(g_pShaderRenderMode);
        g_pShaderRenderMode = NULL;
    }
    if (g_pUnusedLandscapeObject != NULL) {
        operator delete(g_pUnusedLandscapeObject);
        g_pUnusedLandscapeObject = NULL;
    }
    if (g_pBlendTextureRenderMode != NULL) {
        operator delete(g_pBlendTextureRenderMode);
        g_pBlendTextureRenderMode = NULL;
    }
}
