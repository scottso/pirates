#include "render/InterfaceTexture.h"

#include <new>
#include <string.h>

#include <NiBltSource.h>
#include <NiDX9BltSourceData.h>
#include <NiDX9RenderTarget.h>
#include <NiDX9RenderedTextureData.h>
#include <NiImageConverter.h>
#include <NiPixelData.h>
#include <NiSourceTexture.h>

#include "core/AssetIndex.h"
#include "core/FileStream.h"
#include "game/GameGlobals.h"
#include "game/GameState.h"
#include "render/FShadowManager.h"
#include "render/FrameRender.h"
#include "render/Renderer.h"
#include "render/SneakLighting.h"
#ifdef PIRATES_MODERN
#include "ui/PadLegend.h"
#endif

enum {
    SNAPSHOT_SIZE = 0x400,
    SMALL_SCREENSHOT_SIZE = 0x200,  // below a SNAPSHOT_SIZE wide window
    // The screen id bits a snapshot is drawn with: SNAPALL sets them, the other SNAP names clear SNAP_HIDDEN_BITS.
    SNAP_ALL_BITS = SCREEN_DRAW_BACKDROP | SCREEN_DRAW_WIDGETS,
    SNAP_HIDDEN_BITS = SCREEN_DRAW_SCREEN_POLYS | SCREEN_DRAW_INTERFACE | SCREEN_DRAW_WIDGETS,
};

// ---- PCX images: 8 bits per pixel, run-length encoded, with the 256-colour palette at the end of the file

enum {
    PCX_MANUFACTURER = 10,
    PCX_MIN_VERSION = 5,  // the version with the palette at the end
    PCX_RLE = 1,
    PCX_PALETTE_MARKER = 12,
    PCX_PALETTE_SIZE = 256 * 3,
    PCX_RUN = 0xc0,  // the two top bits of a run count
    PCX_RUN_LENGTH = 0x3f,
    PCX_TRANSPARENT = 0xff,  // the colour index decoded with alpha 0
    PCX_NO_LEFT = 9999,
};

struct PcxHeader {
    unsigned char manufacturer;
    unsigned char version;
    unsigned char encoding;
    unsigned char bitsPerPixel;
    unsigned short xMin;
    unsigned short yMin;
    unsigned short xMax;
    unsigned short yMax;
    unsigned short hDpi;
    unsigned short vDpi;
    unsigned char colourMap[48];
    unsigned char reserved;
    unsigned char planes;
    unsigned short bytesPerLine;
    unsigned short paletteInfo;
    unsigned short hScreenSize;
    unsigned short vScreenSize;
    unsigned char filler[54];
};

// The last image DecodePcx read, as RGBA (CreatePcxTexture takes the pixels and frees them).
static int s_pcxLeft;    // the opaque pixels' bounds; nothing reads them
static int s_pcxTop;
static int s_pcxRight;
static int s_pcxBottom;
static int s_pcxHeight;
static int s_pcxWidth;
static unsigned char* s_pcxPixels;

// The width of the power of two texture that holds size pixels.
static int TextureSizeFor(int size)
{
    int textureSize = 1;
    while (textureSize < size) {
        textureSize *= 2;
    }
    return textureSize;
}

bool DecodePcx(const unsigned char* data, int size)
{
    const unsigned char* palette = data + size - PCX_PALETTE_SIZE;
    const PcxHeader* header = reinterpret_cast<const PcxHeader*>(data);
    if (palette[-1] != PCX_PALETTE_MARKER) {
        return false;
    }
    const unsigned char* src = data + sizeof(PcxHeader);
    if (header->manufacturer != PCX_MANUFACTURER || header->version < PCX_MIN_VERSION ||
        header->encoding != PCX_RLE || header->bitsPerPixel != 8 || header->planes != 1) {
        return false;
    }
    s_pcxWidth = header->xMax - header->xMin + 1;
    s_pcxHeight = header->yMax - header->yMin + 1;
    int remaining = s_pcxWidth * s_pcxHeight;
    int x = 0;
    int rows = 0;
    s_pcxPixels = new unsigned char[remaining * 4];
    if (s_pcxPixels == NULL) {
        return false;
    }
    unsigned char* out = s_pcxPixels;
    // Per row, where its first and last opaque runs end.
    int* rowFirst = new int[s_pcxHeight];
    rowFirst[0] = 0;
    int* rowLast = new int[s_pcxHeight];
    rowLast[0] = 0;
    while (remaining != 0) {
        unsigned char value = *src++;
        unsigned char run;
        if ((value & PCX_RUN) == PCX_RUN) {
            run = value & PCX_RUN_LENGTH;
            value = *src++;
        } else {
            run = 1;
        }
        remaining -= run;
        x += run;
        const unsigned char* colour = palette + value * 3;
#ifdef PIRATES_BUGFIX
        // Index 255 is no colour key in any shipped picture: it is a bright colour inside the subject (the daughter's
        // white highlights), which drew as holes.
        unsigned char alpha = 0xff;
#else
        unsigned char alpha = value == PCX_TRANSPARENT ? 0 : 0xff;
#endif
        while (run--) {
            *out++ = colour[0];
            *out++ = colour[1];
            *out++ = colour[2];
            *out++ = alpha;
        }
        if (value != PCX_TRANSPARENT) {
            if (rowFirst[rows] == 0) {
                rowFirst[rows] = x;
            }
            rowLast[rows] = x + run - 1;
        }
        if (x >= s_pcxWidth) {
            x = 0;
            rows++;
        }
    }
    int top = 0;
    while (top < rows && rowFirst[top] == 0) {
        top++;
    }
    int bottom = rows - 1;
    while (bottom > 0 && rowLast[bottom] == 0) {
        bottom--;
    }
    int left = PCX_NO_LEFT;
    int right = -1;
    for (int row = top; row <= bottom; row++) {
        if (rowFirst[row] < left) {
            left = rowFirst[row];
        }
        if (rowLast[row] > right) {
            right = rowLast[row];
        }
    }
    s_pcxTop = top;
    s_pcxLeft = left - 1;
    s_pcxBottom = bottom;
    s_pcxRight = right - 1;
    delete[] rowFirst;
    delete[] rowLast;
    return src + 1 == palette;
}

bool LoadPcx(const char* path)
{
    AssetStream file;
    file.Open(path, FM_Read, FF_None, FILE_STREAM_BUFFER_SIZE);
    DWORD length = file.GetLength();
    unsigned char* data = new unsigned char[length];
    file.Read(data, length);
    bool decoded = DecodePcx(data, length);
    file.Close();
    if (data != NULL) {
        delete[] data;
    }
    return decoded;
}

NiTexture* CreatePcxTexture(const char* path, int x, int y, int* width, int* height)
{
    if (path == NULL) {
        return NULL;
    }
    LoadPcx(path);
    if (*width == 0) {
        *width = s_pcxWidth - x;
    }
    if (*height == 0) {
        *height = s_pcxHeight - y;
    }
    int textureWidth = TextureSizeFor(*width);
    int textureHeight = TextureSizeFor(*height);
    NiPixelData* pixels = new NiPixelData(textureWidth, textureHeight, NiPixelFormat::RGBA32);
    int sourceRow = s_pcxWidth * 4;
    unsigned char* dest = pixels->GetPixels();
    const unsigned char* src = s_pcxPixels + (s_pcxWidth * y + x) * 4;
    for (int row = 0; row < textureHeight; row++) {
        if (row < *height) {
            memcpy(dest, src, *width * 4);
            if (*width < textureWidth) {
                memset(dest + *width * 4, 0, (textureWidth - *width) * 4);
            }
        } else {
            memset(dest, 0, textureWidth * 4);
        }
        dest += textureWidth * 4;
        src += sourceRow;
    }
    delete[] s_pcxPixels;
    NiSourceTexture* texture = NiSourceTexture::Create(pixels);
    texture->DestroyAppPixelData();
    return texture;
}

NiTexture* CreateTgaTexture(const char* path, int x, int y, int* width, int* height)
{
    if (path == NULL) {
        return NULL;
    }
    char fileName[256];
    strcpy(fileName, path);
    NiPixelData* image = NiImageConverter::GetImageConverter()->ReadImageFile(fileName, NULL);
    if (*width == 0) {
        *width = image->GetWidth() - x;
    }
    if (*height == 0) {
        *height = image->GetHeight() - y;
    }
    int textureWidth = TextureSizeFor(*width);
    int textureHeight = TextureSizeFor(*height);
    int stride = image->GetPixelStride();
    NiPixelData* pixels = new NiPixelData(textureWidth, textureHeight, image->GetPixelFormat());
    int destRow = pixels->GetWidth() * stride;
    int sourceRow = image->GetWidth() * stride;
    unsigned char* dest = pixels->GetPixels();
    const unsigned char* src = image->GetPixels() + sourceRow * y + stride * x;
    for (int row = 0; row < textureHeight; row++) {
        if (row < *height) {
            memcpy(dest, src, *width * stride);
            if (*width < textureWidth) {
                memset(dest + *width * stride, 0, (textureWidth - *width) * stride);
            }
        } else {
            memset(dest, 0, destRow);
        }
        dest += destRow;
        src += sourceRow;
    }
    NiSourceTexture* texture = NiSourceTexture::Create(pixels);
    texture->DestroyAppPixelData();
    delete image;
    return texture;
}

// The engine keeps a render target's colour surface to itself.
struct RenderTargetSurface : public NiDX9RenderTarget {
    static LPDIRECT3DSURFACE9 Of(NiDX9RenderTarget* target) {
        return target->*(&RenderTargetSurface::m_pkRenderTarget);
    }
};

NiTexture* CreateSnapshotTexture(int width, int height)
{
    RenderTexture* capture = new RenderTexture;
    capture->Create(DrawScene, width, height);
    if (capture->GetTexture() == NULL) {
        int emptyWidth;
        int emptyHeight;
        return LoadInterfaceTexture("empty.dds", 0, 0, &emptyWidth, &emptyHeight);
    }
    capture->Render(0.0f);
    NiBltSourcePtr spBlt;
    NiPixelDataPtr spPixels;
    LPDIRECT3DSURFACE9 target = RenderTargetSurface::Of(
        static_cast<NiDX9RenderedTextureData*>(capture->GetTexture()->GetRendererData())->GetTarget());
    spPixels = new NiPixelData(width, height, NiPixelFormat::RGBA32);
    spBlt = NiBltSource::Create(spPixels);
    LPDIRECT3DSURFACE9 copy = static_cast<NiDX9BltSourceData*>(spBlt->GetRendererData())->GetSurface();
    GetD3DDevice()->GetRenderTargetData(target, copy);
    delete capture;
    D3DLOCKED_RECT locked;
    copy->LockRect(&locked, NULL, 0);
#ifdef PIRATES_MODERN
    // A capture at the back buffer's size goes into the top left corner of a power-of-two texture (the engine makes
    // source textures of no other size); the caller shows the width x height corner. A row is width * 4 bytes, which
    // can be less than the surface's pitch. Vanilla's 1024 x 1024 fills its texture.
    NiPixelDataPtr spTexturePixels =
        new NiPixelData(NextPowerOfTwo(width), NextPowerOfTwo(height), NiPixelFormat::RGBA32);
    int rowBytes = width * 4;
    int destPitch = spTexturePixels->GetWidth() * 4;
    unsigned char* dest = spTexturePixels->GetPixels();
    memset(dest, 0, destPitch * spTexturePixels->GetHeight());
#else
    NiPixelData* spTexturePixels = spPixels;
    int rowBytes = locked.Pitch;
    int destPitch = locked.Pitch;
    unsigned char* dest = spPixels->GetPixels();
#endif
    for (int row = 0; row < height; row++) {
        memcpy(dest, static_cast<unsigned char*>(locked.pBits) + locked.Pitch * row, rowBytes);
        // BGRA to RGBA, opaque.
        for (int i = 0; i < rowBytes; i += 4) {
            dest[i] ^= dest[i + 2];
            dest[i + 2] ^= dest[i];
            dest[i] ^= dest[i + 2];
            dest[i + 3] = 0xff;
        }
        dest += destPitch;
    }
    copy->UnlockRect();
    return NiSourceTexture::Create(spTexturePixels);
}

NiTexture* CreateScreenShotTexture(NiPixelData* shot, int width, int height)
{
    NiPixelDataPtr spPixels = new NiPixelData(width, height, NiPixelFormat::RGBA32);
    float stepY = (float)shot->GetHeight() / height;
    float stepX = (float)shot->GetWidth() / width;
    int stride = spPixels->GetPixelStride();
    int shotStride = shot->GetPixelStride();
    for (int y = 0; y < height; y++) {
        unsigned char* dest = spPixels->GetPixels() + spPixels->GetWidth() * spPixels->GetPixelStride() * y;
        const unsigned char* src = shot->GetPixels() + (int)(y * stepY) * shot->GetWidth() * shot->GetPixelStride();
        float shotX = 0.0f;
        int column = 0;
        for (int x = 0; x < width; x++) {
            const unsigned char* pixel = src + column * shotStride;
            shotX += stepX;
            // BGRA to RGBA.
            dest[0] = pixel[2];
            dest[1] = pixel[1];
            dest[2] = pixel[0];
            dest[3] = pixel[3];
            column = (int)shotX;
            dest += stride;
        }
    }
    return NiSourceTexture::Create(spPixels);
}

NiTexture* LoadInterfaceTexture(const char* name, int x, int y, int* width, int* height)
{
    if (name == NULL) {
        return NULL;
    }
    if (_strnicmp(name, "SNAP", 4) == 0) {
        if (_strnicmp(name, "SNAPALL", 7) == 0) {
            PushScreenState(g_screenId | SNAP_ALL_BITS);
        } else {
            PushScreenState(g_screenId & ~SNAP_HIDDEN_BITS);
        }
#ifdef PIRATES_MODERN
        // Modern resolutions: a picture shown whole (no rectangle asked for) is taken at the back buffer's size and
        // shown 1:1 (the width x height corner of its texture); vanilla takes 1024 x 1024 whatever the screen.
        unsigned int snapWidth = SNAPSHOT_SIZE;
        unsigned int snapHeight = SNAPSHOT_SIZE;
        if ((*width | *height | x | y) == 0) {
            GetFrameCaptureSize(&snapWidth, &snapHeight);
        }
        NiTexture* texture;
        {
            // The pad's legend belongs to the screen over the snapshot, not to the picture (ui/PadLegend.h).
            PadLegendHidden noLegend;
            texture = CreateSnapshotTexture(snapWidth, snapHeight);
        }
        PopScreenState();
        g_bSnapshotTaken = true;
        if ((*width | *height | x | y) == 0) {
            *width = snapWidth;
            *height = snapHeight;
        }
#else
        NiTexture* texture = CreateSnapshotTexture(SNAPSHOT_SIZE, SNAPSHOT_SIZE);
        PopScreenState();
        g_bSnapshotTaken = true;
        if ((*width | *height | x | y) == 0) {
            *width = SNAPSHOT_SIZE;
            *height = SNAPSHOT_SIZE;
        }
#endif
        if (g_pSneakShadows != NULL) {
            g_pSneakShadows->ClearFrameLists();
        }
        return texture;
    }
    if (_stricmp(name, "SNAPWITHMENUS") == 0) {
#ifdef PIRATES_MODERN
        PadLegendHidden noLegend;
#endif
        NiTexture* texture = CreateSnapshotTexture(SNAPSHOT_SIZE, SNAPSHOT_SIZE);
        g_bSnapshotTaken = true;
        if ((*width | *height | x | y) == 0) {
            *width = SNAPSHOT_SIZE;
            *height = SNAPSHOT_SIZE;
        }
        return texture;
    }
    if (_stricmp(name, "SHOT") == 0) {
        int shotWidth = SNAPSHOT_SIZE;
        int shotHeight = SNAPSHOT_SIZE;
        if (g_windowWidth < SNAPSHOT_SIZE) {
            shotWidth = SMALL_SCREENSHOT_SIZE;
            shotHeight = SMALL_SCREENSHOT_SIZE;
        }
        NiPixelDataPtr spShot = g_spRenderer->TakeScreenShot(NULL);
#ifdef PIRATES_BUGFIX
        NiTexture* texture;
        if (spShot == NULL) {
            int emptyWidth = 0;
            int emptyHeight = 0;
            texture = LoadInterfaceTexture("empty.dds", 0, 0, &emptyWidth, &emptyHeight);
        } else {
            texture = CreateScreenShotTexture(spShot, shotWidth, shotHeight);
        }
#else
        NiTexture* texture = CreateScreenShotTexture(spShot, shotWidth, shotHeight);
#endif
        if ((*width | *height | x | y) == 0) {
            *width = shotWidth;
            *height = shotHeight;
        }
        return texture;
    }
    const char* extension = name + strlen(name) - 4;
    if (_stricmp(extension, ".PCX") == 0) {
        return CreatePcxTexture(name, x, y, width, height);
    }
    if (_stricmp(extension, ".TGA") == 0) {
        return CreateTgaTexture(name, x, y, width, height);
    }
    if (_stricmp(extension, ".DDS") == 0) {
        NiTexture* texture = LoadTexture(name, NULL);
        if (*width == 0 && *height == 0) {
            *width = texture->GetWidth();
            *height = texture->GetHeight();
        }
        return texture;
    }
    return NULL;
}
