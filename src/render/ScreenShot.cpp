#include "render/ScreenShot.h"

#include <stdio.h>

#include <NiDX9Renderer.h>
#include <NiPixelData.h>

#include "core/FileStream.h"
#include "game/GameGlobals.h"
#include "game/GameState.h"
#include "render/FrameRender.h"
#include "render/Renderer.h"

PiratesScreenShot* g_pScreenShot;

// A .tga file's header, written field by field (the struct has padding).
struct TgaFileHeader {
    unsigned char idLength;
    unsigned char colorMapType;
    unsigned char imageType;  // 2: true colour, uncompressed
    unsigned short colorMapStart;
    unsigned short colorMapLength;
    unsigned char colorMapDepth;
    unsigned short originX;
    unsigned short originY;
    unsigned short width;
    unsigned short height;
    unsigned char bitsPerPixel;
    unsigned char descriptor;  // 0x20: the first row is the top one
};

static const int s_tgaWriteError = 13;

// 0, or s_tgaWriteError when a field could not be written.
static int WriteTgaHeader(FILE* file, const TgaFileHeader* header) {
    fwrite(&header->idLength, 1, 1, file);
    fwrite(&header->colorMapType, 1, 1, file);
    fwrite(&header->imageType, 1, 1, file);
    fwrite(&header->colorMapStart, 2, 1, file);
    fwrite(&header->colorMapLength, 2, 1, file);
    fwrite(&header->colorMapDepth, 1, 1, file);
    fwrite(&header->originX, 2, 1, file);
    fwrite(&header->originY, 2, 1, file);
    fwrite(&header->width, 2, 1, file);
    fwrite(&header->height, 2, 1, file);
    fwrite(&header->bitsPerPixel, 1, 1, file);
    return fwrite(&header->descriptor, 1, 1, file) != 1 ? s_tgaWriteError : 0;
}

// Writes the pixels (top row first) as an uncompressed true-colour .tga; 0, or s_tgaWriteError.
static int WriteTgaFile(const char* path, unsigned short width, unsigned short height, unsigned char bitsPerPixel,
                        const void* pixels) {
    FILE* file = fopen(path, "wb");
#ifdef PIRATES_BUGFIX
    if (file == NULL) {
        return s_tgaWriteError;  // a read-only folder
    }
#endif
    TgaFileHeader header;
    header.idLength = 0;
    header.colorMapType = 0;
    header.colorMapStart = 0;
    header.colorMapLength = 0;
    header.originX = 0;
    header.originY = 0;
    header.imageType = 2;
    header.colorMapDepth = bitsPerPixel;
    header.width = width;
    header.height = height;
    header.bitsPerPixel = bitsPerPixel;
    header.descriptor = 0x20;
    if (WriteTgaHeader(file, &header) == 0 && fwrite(pixels, width * height * bitsPerPixel / 8, 1, file) == 1) {
        fclose(file);
        return 0;
    }
    fclose(file);
    return s_tgaWriteError;
}

void ScreenShot::SetName(String name) {
    m_name = name;
}

bool ScreenShot::Take() {
    if (!m_dirCreated) {
        CreateDirectoryA(".\\ScreenShots", NULL);
        m_dirCreated = true;
    }
    for (int i = 0; i < 9999; i++) {
        String path;
        path.Format(".\\ScreenShots\\%s%04d.tga", m_name.m_chars, i);
        if (!DoesPathExist(path.m_chars)) {
            path.Unlock();
            return Save(path.m_chars);
        }
    }
    return false;
}

bool ScreenShot::Save(const char* path) {
    if (!PrepareFrame()) {
        return false;
    }
    unsigned int width = g_spRenderer->GetBackbufferWidth();
    unsigned int height = g_spRenderer->GetBackbufferHeight();
    NiPixelData* frame = g_spRenderer->TakeScreenShot(NULL);
    if (frame == NULL) {
        return false;
    }
    int error = WriteTgaFile(path, (unsigned short)width, (unsigned short)height, 32, frame->GetPixels());
    delete frame;
    return error == 0;
}

PiratesScreenShot::PiratesScreenShot() {
    SetName("PiratesScreenShot");
    m_bRedrawWithoutInterface = false;
}

bool PiratesScreenShot::PrepareFrame() {
    if (m_bRedrawWithoutInterface) {
        PushScreenState(g_screenId & ~SCREEN_DRAW_INTERFACE);
        DrawScene();
        PopScreenState();
        m_bRedrawWithoutInterface = false;
    }
    return true;
}
