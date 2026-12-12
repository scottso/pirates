// The Metal side of libd3d9metal as the Direct3D side sees it: plain C++, opaque handles, no Apple types (the
// Objective-C++ files behind it are backend.mm, frame.mm, resources.mm, pipelines.mm, draw.mm and present.mm). The state
// enums below carry Direct3D 9's numeric values (D3DBLEND_*, D3DCMP_*, ...), so the Direct3D side hands states over
// without translating them and the Metal side does the one mapping.
#pragma once

#include <cstddef>
#include <cstdint>

#include "ff_shared.h"
#include "sm1_translate.h"

namespace d3d9metal::mtl {

struct Device;
struct Texture;
struct Buffer;
struct Shader;   // a translated vs_1_x / ps_1_x function, compiled

// Whether this machine has a Metal device, and its name (MTLDevice.name; "" if there is none).
const char* DeviceName();

// The device for the window a Direct3D device was created on (sdlWindow is the SDL_Window* the game passes as HWND).
// The back buffer is a private BGRA8 texture of width x height pixels, scaled to the window's drawable at Present.
// presentInterval is D3DPRESENT_INTERVAL_*: only IMMEDIATE (0x80000000) turns display sync off.
// samples: the back buffer's (and the automatic depth buffer's) sample count, 1 for none, from EffectiveSamples.
Device* Create(void* sdlWindow, int width, int height, unsigned samples, unsigned presentInterval, char* error,
               size_t errorSize);
void Destroy(Device* device);

// Waits for the GPU to go idle, then resizes the back buffer and applies the interval. The back buffer's Texture
// handle changes: ask for it again.
bool Resize(Device* device, int width, int height, unsigned samples, unsigned presentInterval);

// Whether the Metal device can render with this many samples per pixel (2, 4 or 8; 1 is always true).
bool SupportsSampleCount(unsigned samples);
// The sample count the back buffer gets for a requested count (D3DMULTISAMPLE_TYPE's value): PIRATES_D3D9METAL_MSAA=2|4|8
// replaces the request (the option that is not in the game yet), then the count is lowered to the nearest the device
// supports. 1: no multisampling.
unsigned EffectiveSamples(unsigned requested);
Texture* BackBuffer(Device* device);

// Ends the frame: scales the back buffer to the window and presents it.
void Present(Device* device);

// The back buffer as BGRA8 rows (waits for the GPU). Screenshots and the headless script.
bool ReadBackBuffer(Device* device, void* destination, size_t pitch);

uint64_t FramesPresented(const Device* device);

// ---- Textures --------------------------------------------------------------------------------------------------

enum class PixFmt : uint8_t {
    None, BGRA8, B5G6R5, BGR5A1, A8, R8, RG8, RG8Snorm, BC1, BC2, BC3, Depth32Stencil8, Depth16,
};
// What sampling returns for the channels the Direct3D format lacks (an X8R8G8B8 texture has alpha 1; L8 is RRR1).
enum class Swizzle : uint8_t { None, AlphaOne, L8, A8L8 };
// How the CPU rows of a Direct3D format become rows of the Metal one on upload.
enum class Conv : uint8_t { None, A4R4G4B4ToBGRA8, A4L4ToRG8 };

struct TextureDesc {
    PixFmt format;
    Swizzle swizzle;
    uint32_t width, height, levels;
    bool renderTarget;  // also usable as a render pass attachment
    // Above 1 (render targets and depth only, one level): a colour target keeps a multisampled texture that its passes
    // draw into and resolve into the ordinary one (everything that reads the target reads that one); a depth target is
    // multisampled itself (nothing samples or reads it).
    uint32_t samples = 1;
};

Texture* TextureCreate(Device* device, const TextureDesc& desc);
// The texture is retired: the GPU may still be reading it.
void TextureDestroy(Device* device, Texture* texture);
// Rows of a level's rectangle (texels; block aligned for the BC formats), through the frame's upload ring and a blit
// that runs before the frame's render passes. If the frame has already used the texture, it is replaced by a copy
// first (the earlier draws keep the old contents).
void TextureUpload(Device* device, Texture* texture, unsigned level, unsigned x, unsigned y, unsigned width,
                   unsigned height, const void* rows, unsigned pitch, Conv conv);
// Waits for the GPU, then copies the whole level out (rows tightly at `pitch`). False if it is not readable.
bool TextureReadback(Device* device, Texture* texture, unsigned level, void* destination, unsigned pitch);

// ---- Buffers ---------------------------------------------------------------------------------------------------

enum class LockMode : uint8_t { Normal, Discard, NoOverwrite, ReadOnly };

Buffer* BufferCreate(Device* device, size_t length);
void BufferDestroy(Device* device, Buffer* buffer);
// A pointer to the contents at offset. A write lock that the GPU may still be reading (the buffer was used by a frame
// that has not finished) is moved to a fresh buffer first, with the old contents unless Discard; NoOverwrite writes
// into the live one.
void* BufferLock(Device* device, Buffer* buffer, size_t offset, LockMode mode);
// The current contents, for the debug scan of strip indices (CPU reads of a buffer the GPU only reads).
const void* BufferData(const Buffer* buffer);

// ---- Shaders ---------------------------------------------------------------------------------------------------

// Translates a vs_1_x / ps_1_x token stream, compiles it (MSL 2.4, no fast math) and keeps the generated source in the
// runtime cache (~/Library/Caches/pirates64/d3d9metal/, PIRATES_D3D9METAL_CACHE=0 turns the cache off). The library is
// compiled in the background; a translation error returns false with *error, a compile error shows at the first draw
// that uses the shader (the draw is skipped).
bool ShaderCreate(Device* device, const uint32_t* tokens, size_t count, Sm1Result* result, Shader** shader,
                  std::string* error);
void ShaderDestroy(Device* device, Shader* shader);
uint64_t ShaderId(const Shader* shader);
// The pixel shader's Sm1Result::coordMask (which stages' coordinates it reads: the only projected stages that matter).
uint32_t ShaderCoordMask(const Shader* shader);

// ---- Drawing ---------------------------------------------------------------------------------------------------

enum Primitive : uint8_t {
    PrimPointList = 1, PrimLineList = 2, PrimLineStrip = 3, PrimTriangleList = 4, PrimTriangleStrip = 5,
    PrimTriangleFan = 6,
};

// The vertex attribute slots of the shaders (the [[attribute(n)]] of fixedfunc.metal), one per D3DDECLUSAGE that is
// used, in the order of the plan.
enum Attr : uint8_t {
    AttrPosition = 0, AttrNormal = 1, AttrTexcoord0 = 2 /* 2..9 */, AttrColor0 = 10, AttrColor1 = 11, AttrFog = 12,
    AttrPointSize = 13, AttrBlendWeight = 14, AttrBlendIndices = 15, AttrCount = 16,
};
// Vertex element types (what the shader sees as float4).
enum class VtxFmt : uint8_t {
    Float1, Float2, Float3, Float4, Color, UByte4, Short2, Short4, UByte4N, Short2N, Short4N, UShort2N, UShort4N,
    Half2, Half4,
};
constexpr unsigned kMaxStreams = 8;

struct VertexElement {
    uint8_t attr;    // Attr
    uint8_t stream;
    uint16_t offset;
    VtxFmt format;
};
struct VertexLayout {
    VertexElement elements[AttrCount];
    uint8_t count;
    uint32_t strides[kMaxStreams];
    uint64_t hash;   // of the elements and strides
};

struct StreamBinding {
    Buffer* buffer;          // null: no stream (or UP data)
    uint32_t offset;         // bytes
    const void* data;        // DrawPrimitiveUP: copied into the frame's ring
    uint32_t dataSize;
};

struct SamplerDesc {         // D3DSAMP_* values
    uint8_t minFilter, magFilter, mipFilter, addressU, addressV, maxAnisotropy, maxMipLevel, pad;
    uint32_t borderColor;
};

struct BlendState {
    uint8_t enable, srcColor, dstColor, opColor, srcAlpha, dstAlpha, opAlpha;
    uint8_t writeMask;       // D3DCOLORWRITEENABLE_*
    uint32_t factor;         // D3DRS_BLENDFACTOR
};

struct DepthStencilState {
    uint8_t depthEnable, depthWrite, depthFunc;
    uint8_t stencilEnable, stencilFunc, stencilFail, stencilZFail, stencilPass;
    uint8_t stencilMask, stencilWriteMask;
    uint8_t twoSided, ccwFunc, ccwFail, ccwZFail, ccwPass, pad;
};

struct DrawCall {
    uint8_t primitive;
    uint32_t vertexCount;
    uint32_t vertexStart;    // DrawPrimitive
    bool indexed;
    uint32_t indexStart;     // in indices
    int32_t baseVertex;
    bool index32;
    Buffer* indexBuffer;
    const void* indexData;   // DrawIndexedPrimitiveUP
    uint32_t indexDataSize;

    Texture* color;
    Texture* depth;
    VertexLayout layout;
    StreamBinding streams[kMaxStreams];

    FFKey key;               // the fixed-function pipeline (when vs or ps is null)
    FFConstants constants;
    Shader* vs;              // translated shaders: null means the fixed-function stage, which reads buffer(18)
    Shader* ps;
    uint32_t psSpec;         // Sm1PixelSpec of the translated pixel shader for this draw state (part of the pipeline key)
    uint64_t vsId, psId;     // the shaders' ids (ShaderId), 0 for the fixed-function stage
    const float* vsConstants;  // float4[256] and float4[8]; valid during the Draw call
    const float* psConstants;
    Sm1VsExtra vsExtra;
    Sm1PsExtra psExtra;
    Texture* textures[kFFStages];
    SamplerDesc samplers[kFFStages];

    BlendState blend;
    DepthStencilState depthStencil;
    uint8_t cull;            // D3DCULL_*
    uint8_t wireframe;
    uint8_t scissorEnable;
    uint8_t stencilRef;
    int32_t scissor[4];      // left, top, right, bottom
    float viewport[6];       // x, y, width, height, minZ, maxZ
    float depthBias, slopeScaleDepthBias;
    int32_t alphaTestCompare;  // unused: in the key
};

// Draws with the fixed-function pipeline into draw.color/depth, opening or switching the render pass as needed.
void Draw(Device* device, const DrawCall& draw);

constexpr unsigned kClearTarget = 1, kClearZ = 2, kClearStencil = 4;
// D3DClear with the viewport and scissor already intersected into rects (left, top, right, bottom quadruples; none:
// the whole target). A full-target clear before anything is drawn becomes the load action of the next pass.
void Clear(Device* device, Texture* color, Texture* depth, unsigned flags, uint32_t colorArgb, float z, unsigned stencil,
           const int32_t* rects, unsigned rectCount);

// Texel rectangle copy between textures: same format and size is a blit, otherwise a quad pass (linear or point).
bool StretchRect(Device* device, Texture* source, const int32_t* sourceRect, Texture* destination,
                 const int32_t* destinationRect, bool linear);

// For every level of both: GPU to GPU copy of a whole level (same format and size).
bool CopyTexture(Device* device, Texture* source, unsigned sourceLevel, Texture* destination, unsigned destinationLevel);

// Ends the open render pass (a Direct3D EndScene has no meaning in Metal; this is for tests and Present).
void FlushPass(Device* device);

// Debug counters for the report at device release.
struct Stats {
    uint64_t draws, drawsSkippedNoPso, passes, psoCreated, textureUploads, textureRenames, bufferRenames, clearQuads;
    uint64_t vertexFunctions, fragmentFunctions, pipelineCount;  // specialised functions and pipelines alive
    uint64_t shadersCreated, shaderCacheHits, shaderCacheWrites;
    uint64_t pixelVariants;   // translated pixel shader functions made, one per shader and draw state (Sm1PixelSpec)
    double shaderTranslateSeconds, shaderCompileSeconds, psoCreateSeconds;
};
Stats GetStats(const Device* device);

}  // namespace d3d9metal::mtl
