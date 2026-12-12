#include "pso_cache.h"


namespace d3d9metal::mtl {

uint64_t HashBytes(const void* data, size_t size) {
    uint64_t hash = 1469598103934665603ull;
    const uint8_t* bytes = (const uint8_t*)data;
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

size_t PsoKeyHash::operator()(const PsoKey& key) const {
    return (size_t)HashBytes(&key, sizeof(key));
}
size_t DepthStencilKeyHash::operator()(const DepthStencilKey& key) const {
    return (size_t)HashBytes(&key, sizeof(key));
}
size_t SamplerKeyHash::operator()(const SamplerKey& key) const {
    return (size_t)HashBytes(&key, sizeof(key));
}

PsoKey MakePsoKey(const DrawCall& draw, bool targetHasAlpha, uint8_t colorFormat, uint8_t depthFormat,
                  uint32_t sampleCount) {
    PsoKey key;
    memset(&key, 0, sizeof(key));
    // A translated stage is its shader's id (high bit set); the fixed-function stage the hash of its key words.
    key.vsId = draw.vsId != 0 ? (draw.vsId | (1ull << 63)) : HashBytes(draw.key.vs, sizeof(draw.key.vs));
    key.psId = draw.psId != 0 ? (draw.psId | (1ull << 63)) : HashBytes(draw.key.ps, sizeof(draw.key.ps));
    key.pixelSpec = draw.psId != 0 ? (uint16_t)draw.psSpec : 0;
    key.layoutHash = draw.layout.hash;
    key.colorFormat = colorFormat;
    key.depthFormat = depthFormat;
    key.blendEnable = draw.blend.enable;
    if (draw.blend.enable) {
        key.srcColor = draw.blend.srcColor;
        key.dstColor = draw.blend.dstColor;
        key.opColor = draw.blend.opColor;
        key.srcAlpha = draw.blend.srcAlpha;
        key.dstAlpha = draw.blend.dstAlpha;
        key.opAlpha = draw.blend.opAlpha;
    }
    key.writeMask = draw.blend.writeMask;
    key.targetHasAlpha = targetHasAlpha;
    key.sampleCount = (uint8_t)sampleCount;
    return key;
}

DepthStencilKey MakeDepthStencilKey(const DepthStencilState& state, uint8_t depthFormat) {
    DepthStencilKey key;
    memset(&key, 0, sizeof(key));
    key.state = state;
    key.depthFormat = depthFormat;
    // Fields GetDepthStencil does not read for this state are cleared, so equal states share one key.
    DepthStencilState& k = key.state;
    if (!k.depthEnable) {
        k.depthWrite = 0;
        k.depthFunc = 0;
    }
    if (!k.stencilEnable) {
        k.stencilFunc = k.stencilFail = k.stencilZFail = k.stencilPass = 0;
        k.stencilMask = k.stencilWriteMask = 0;
        k.twoSided = 0;
    }
    if (!k.twoSided) {
        k.ccwFunc = k.ccwFail = k.ccwZFail = k.ccwPass = 0;
    }
    return key;
}

}  // namespace d3d9metal::mtl
