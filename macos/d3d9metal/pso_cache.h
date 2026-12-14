// Keys of the Metal pipeline, depth-stencil and sampler caches (plain data with a hash; the caches themselves, which
// hold Metal objects, are in pipelines.mm).
#pragma once

#include <cstring>

#include "metal_backend.h"

namespace d3d9metal::mtl {

// Plan: key = {VS id, PS id, vertex layout hash, blend state, write mask, colour / depth / stencil formats}.
struct PsoKey {
    uint64_t vsId, psId, layoutHash;
    uint8_t colorFormat, depthFormat;  // PixFmt
    uint8_t blendEnable, srcColor, dstColor, opColor, srcAlpha, dstAlpha, opAlpha, writeMask;
    uint8_t targetHasAlpha, kind;      // kind: 0 fixed function, 1 clear quad, 2 blit quad
    uint16_t pixelSpec;                // Sm1PixelSpec, a translated pixel shader's (0 for fixed function)
    uint8_t sampleCount;               // rasterSampleCount of the pass (1: none)
    uint8_t a2c;                       // alpha-to-coverage: the shader has no alpha-test discard (see UsesAlphaToCoverage)
    uint8_t pad[8];
    bool operator==(const PsoKey& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};
static_assert(sizeof(PsoKey) == 48, "PsoKey: new fields come out of pad");
struct PsoKeyHash {
    size_t operator()(const PsoKey& key) const;
};

struct DepthStencilKey {
    DepthStencilState state;
    uint8_t depthFormat;
    bool operator==(const DepthStencilKey& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};
struct DepthStencilKeyHash {
    size_t operator()(const DepthStencilKey& key) const;
};

struct SamplerKey {
    SamplerDesc desc;
    bool operator==(const SamplerKey& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};
struct SamplerKeyHash {
    size_t operator()(const SamplerKey& key) const;
};

// Fills the key for a draw (programmable shaders: ids come from the translator, M3).
// Alpha-to-coverage, chosen per draw (the game never sends the NVIDIA ATOC hack, and Gamebryo sets
// D3DRS_MULTISAMPLEANTIALIAS to FALSE, which is ignored here: Metal cannot switch multisampling per draw, and
// honouring it would turn the antialiasing off): a multisampled colour target, the alpha test on with GREATER or
// GREATEREQUAL, no alpha blending, and PIRATES_D3D9METAL_A2C not "0". D3DRS_MULTISAMPLEMASK is ignored too.
constexpr uint32_t kFfA2CBit = 1u << 12;       // in the fixed-function pixel key's word 0 (flags)
bool A2CEnvEnabled();
// ps0: word 0 of the fixed-function pixel key; true when its alpha test is GREATER or GREATEREQUAL.
inline bool FfAlphaTestIsA2CFunc(uint32_t ps0) {
    uint32_t compare = (ps0 >> 8) & 7u;
    return (ps0 & 2048u) != 0 && (compare == 4u || compare == 6u);
}
bool UsesAlphaToCoverage(const DrawCall& draw, uint32_t sampleCount);
PsoKey MakePsoKey(const DrawCall& draw, bool targetHasAlpha, uint8_t colorFormat, uint8_t depthFormat,
                  uint32_t sampleCount);
DepthStencilKey MakeDepthStencilKey(const DepthStencilState& state, uint8_t depthFormat);

uint64_t HashBytes(const void* data, size_t size);

}  // namespace d3d9metal::mtl
