// The Metal half of sm1check (Objective-C++ in sm1check_mtl.mm; this header is plain C++ so that sm1check.cpp, which
// includes Wine's headers, never sees Apple's).
#pragma once
#include <string>
#include <vector>

#include "../d3d9metal/sm1_translate.h"

// Compiles MSL source with newLibraryWithSource as the device does (no fast math; a pixel shader with SM1_SPECIALISED
// defined, its draw state a function constant). False with the compiler's message.
bool MtlCompile(const std::string& source, bool pixelSpecialised, std::string* error);

struct MtlTexture {
    int stage = 0, width = 1, height = 1;
    std::vector<float> rgba;   // width * height * 4
};

struct MtlDraw {
    std::string vsSource, vsEntry, psSource, psEntry;
    float vsConst[256][4] = {};
    float psConst[8][4] = {};
    Sm1VsExtra vsExtra = {};
    Sm1PsExtra psExtra = {};
    bool specialised = true;            // the pixel shader as the device builds it: SM1_SPECIALISED and function constant psSpec
    uint32_t psSpec = 0;                // Sm1PixelSpec(psExtra, the shader's coordMask)
    std::vector<MtlTexture> textures;   // 2D, RGBA32Float, nearest, clamp to edge
};

// Draws one triangle that covers a 1x1 RGBA32Float target (cleared to -7) with the vertex position input v0 =
// (-1,-1,0,1),(3,-1,0,1),(-1,3,0,1) at attribute 0, and reads the pixel back. *discarded is true when the pixel kept
// the clear value.
bool MtlDrawPixel(const MtlDraw& draw, float out[4], bool* discarded, std::string* error);

// B5G6R5Unorm (D3DFMT_R5G6B5) as a render target on this GPU: clear, alpha blend, read back the texel, sample it. True when
// all of it works; *report describes what was read either way.
bool MtlTest565(std::string* report, std::string* error);
