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
    uint8_t pad[9];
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
PsoKey MakePsoKey(const DrawCall& draw, bool targetHasAlpha, uint8_t colorFormat, uint8_t depthFormat,
                  uint32_t sampleCount);
DepthStencilKey MakeDepthStencilKey(const DepthStencilState& state, uint8_t depthFormat);

uint64_t HashBytes(const void* data, size_t size);

}  // namespace d3d9metal::mtl
