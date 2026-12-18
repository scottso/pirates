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

uint64_t HashWords(const void* data, size_t size) {
    uint64_t hash = 0x9e3779b97f4a7c15ull ^ size;
    const uint8_t* bytes = (const uint8_t*)data;
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t word;
        memcpy(&word, bytes + i, 8);
        hash = (hash ^ word) * 0xff51afd7ed558ccdull;
        hash ^= hash >> 32;
    }
    if (i < size) {
        uint64_t word = 0;
        memcpy(&word, bytes + i, size - i);
        hash = (hash ^ word) * 0xff51afd7ed558ccdull;
        hash ^= hash >> 32;
    }
    return hash * 0xc4ceb9fe1a85ec53ull ^ (hash >> 29);
}

size_t PsoKeyHash::operator()(const PsoKey& key) const {
    return (size_t)HashWords(&key, sizeof(key));
}
size_t DepthStencilKeyHash::operator()(const DepthStencilKey& key) const {
    return (size_t)HashWords(&key, sizeof(key));
}
size_t SamplerKeyHash::operator()(const SamplerKey& key) const {
    return (size_t)HashWords(&key, sizeof(key));
}

bool A2CEnvEnabled() {
    static const bool on = [] {
        const char* value = getenv("PIRATES_D3D9METAL_A2C");
        return value == nullptr || strcmp(value, "0") != 0;
    }();
    return on;
}

bool SsaaEnvEnabled() {
    static const bool on = [] {
        const char* value = getenv("PIRATES_D3D9METAL_SSAA");
        return value != nullptr && value[0] == '1';
    }();
    return on;
}

uint32_t SsaaSelector(uint32_t sampleCount) {
    if (sampleCount < 2 || !SsaaEnvEnabled()) {
        return 0;
    }
    return sampleCount >= 8 ? 3 : sampleCount >= 4 ? 2 : 1;
}

bool UsesAlphaToCoverage(const DrawCall& draw, uint32_t sampleCount) {
    if (SsaaSelector(sampleCount) != 0) {
        return false;   // per-sample shading: the alpha test discards per sample, exactly
    }
    if (sampleCount < 2 || draw.blend.enable || !A2CEnvEnabled()) {
        return false;
    }
    if (draw.ps != nullptr) {
        // Sm1PixelSpec's alpha function: GREATER (5) or GREATEREQUAL (7, which also stands for any function above 8).
        uint32_t func = draw.psExtra.misc[0];
        return func == 5 || func == 7 || func > 8;
    }
    return FfAlphaTestIsA2CFunc(draw.key.ps[0]);
}

PsoKey MakePsoKey(const DrawCall& draw, bool targetHasAlpha, uint8_t colorFormat, uint8_t depthFormat,
                  uint32_t sampleCount) {
    PsoKey key;
    memset(&key, 0, sizeof(key));
    // A translated stage is its shader's id (high bit set); the fixed-function stage the hash of its key words.
    key.vsId = draw.vsId != 0 ? (draw.vsId | (1ull << 63)) : HashWords(draw.key.vs, sizeof(draw.key.vs));
    key.a2c = UsesAlphaToCoverage(draw, sampleCount) ? 1 : 0;
    key.ssaa = (uint8_t)SsaaSelector(sampleCount);
    if (draw.psId != 0) {
        key.psId = draw.psId | (1ull << 63);
    } else if (key.a2c) {
        uint32_t words[FF_PS_WORDS];
        memcpy(words, draw.key.ps, sizeof(words));
        words[0] |= kFfA2CBit;
        key.psId = HashWords(words, sizeof(words));
    } else {
        key.psId = HashWords(draw.key.ps, sizeof(draw.key.ps));
    }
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
