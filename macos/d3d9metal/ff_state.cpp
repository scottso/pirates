#include "ff_state.h"

namespace d3d9metal {

namespace {

// DXVK packs the argument modifiers one bit to the right of Direct3D's: the selector in bits 0-2.
uint32_t PackArg(DWORD arg) {
    uint32_t packed = arg & 7u;
    if (arg & D3DTA_COMPLEMENT) packed |= 8u;
    if (arg & D3DTA_ALPHAREPLICATE) packed |= 16u;
    return packed;
}

// Which of arg0..2 an operation reads (bit 0 arg0, 1 arg1, 2 arg2).
unsigned ArgMask(DWORD op) {
    switch (op) {
        case D3DTOP_DISABLE:
        case D3DTOP_BUMPENVMAP:
        case D3DTOP_BUMPENVMAPLUMINANCE: return 0;
        case D3DTOP_SELECTARG1:
        case D3DTOP_PREMODULATE: return 2;
        case D3DTOP_SELECTARG2: return 4;
        case D3DTOP_MULTIPLYADD:
        case D3DTOP_LERP: return 7;
        default: return 6;
    }
}

float AsFloat(DWORD bits) {
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

void Color(DWORD argb, ffvec4* out) {
    out->v[0] = ((argb >> 16) & 0xff) / 255.0f;
    out->v[1] = ((argb >> 8) & 0xff) / 255.0f;
    out->v[2] = (argb & 0xff) / 255.0f;
    out->v[3] = ((argb >> 24) & 0xff) / 255.0f;
}

void CopyMatrix(const D3DMATRIX& matrix, ffmat4* out) {
    memcpy(out->m, &matrix, sizeof(out->m));
}

}  // namespace

D3DMATRIX MultiplyMatrices(const D3DMATRIX& a, const D3DMATRIX& b) {
    D3DMATRIX result;
    const float* x = &a._11;
    const float* y = &b._11;
    float* r = &result._11;
    for (int row = 0; row < 4; row++) {
        for (int column = 0; column < 4; column++) {
            r[row * 4 + column] = x[row * 4] * y[column] + x[row * 4 + 1] * y[4 + column] +
                                  x[row * 4 + 2] * y[8 + column] + x[row * 4 + 3] * y[12 + column];
        }
    }
    return result;
}

uint64_t HashKey(const FFKey& key, bool vertexSide) {
    uint64_t hash = 1469598103934665603ull ^ (vertexSide ? 1 : 2);
    unsigned count = vertexSide ? FF_VS_WORDS : FF_PS_WORDS;
    const uint32_t* words = vertexSide ? key.vs : key.ps;
    for (unsigned i = 0; i < count; i++) {
        hash ^= words[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

void BuildFFKey(const DeviceState& state, const VertexFlags& vertex, unsigned textureBound, FFKey* key,
                FFBuild* build) {
    memset(key, 0, sizeof(*key));
    memset(build, 0, sizeof(*build));
    const DWORD* rs = state.renderStates;

    // ---- vertex side
    uint32_t flags = 0;
    flags |= vertex.positionT ? 1u : 0u;
    flags |= vertex.hasColor0 ? 2u : 0u;
    flags |= vertex.hasColor1 ? 4u : 0u;
    bool fogEnable = rs[D3DRS_FOGENABLE] != 0;
    flags |= fogEnable ? 8u : 0u;
    flags |= (uint32_t)(rs[D3DRS_FOGVERTEXMODE] & 3) << 4;
    flags |= rs[D3DRS_RANGEFOGENABLE] ? 64u : 0u;
    flags |= vertex.hasFog ? 128u : 0u;
    key->vs[0] = flags;
    for (unsigned i = 0; i < kFFStages; i++) {
        DWORD index = state.stageStates[i][D3DTSS_TEXCOORDINDEX];
        DWORD transform = state.stageStates[i][D3DTSS_TEXTURETRANSFORMFLAGS];
        uint32_t tci = (index >> 16) & 7;
        uint32_t word = (index & 7) | (tci << 3) | ((transform & 7) << 6) | ((transform & D3DTTFF_PROJECTED) ? 512u : 0u);
        key->vs[1 + i] = word;
        if (tci == 1 || tci == 3 || tci == 4) {
            build->lightingUnimplemented = true;  // texgen from the normal: M2
        }
    }
    key->vs[9] = vertex.texcoordDeclMask;
    if (rs[D3DRS_LIGHTING] && !vertex.positionT) {
        for (const LightEntry& light : state.lights) {
            if (light.enabled) {
                build->lightingUnimplemented = true;
                break;
            }
        }
    }

    // ---- pixel side: the stages that run
    unsigned active = 0;
    for (unsigned i = 0; i < kFFStages; i++) {
        const DWORD* data = state.stageStates[i];
        DWORD colorOp = data[D3DTSS_COLOROP];
        if (colorOp == D3DTOP_DISABLE) {
            break;
        }
        // A stage whose colour combiner reads TEXTURE with no texture bound ends the chain (and so do the later ones).
        if (!(textureBound & (1u << i))) {
            unsigned mask = ArgMask(colorOp);
            DWORD a0 = ((mask & 1) ? data[D3DTSS_COLORARG0] : D3DTA_CURRENT) & D3DTA_SELECTMASK;
            DWORD a1 = ((mask & 2) ? data[D3DTSS_COLORARG1] : D3DTA_CURRENT) & D3DTA_SELECTMASK;
            DWORD a2 = ((mask & 4) ? data[D3DTSS_COLORARG2] : D3DTA_CURRENT) & D3DTA_SELECTMASK;
            if (a0 == D3DTA_TEXTURE || a1 == D3DTA_TEXTURE || a2 == D3DTA_TEXTURE) {
                break;
            }
        }
        active++;
    }
    build->activeStages = active;

    uint32_t psFlags = 0;
    psFlags |= rs[D3DRS_SPECULARENABLE] ? 1u : 0u;
    psFlags |= fogEnable ? 2u : 0u;
    psFlags |= (uint32_t)(rs[D3DRS_FOGTABLEMODE] & 3) << 2;
    // Table fog uses z when the projection has no perspective (the vertex is pre-transformed with rhw 1 or the matrix
    // is orthographic); DXVK picks it from the projection, the common case here is w-based. Left to M2 with fog.
    if (rs[D3DRS_ALPHATESTENABLE]) {
        psFlags |= 2048u;
        psFlags |= (uint32_t)((rs[D3DRS_ALPHAFUNC] - 1) & 7) << 8;
    }
    for (unsigned i = 0; i < active; i++) {
        const DWORD* data = state.stageStates[i];
        DWORD colorOp = data[D3DTSS_COLOROP];
        DWORD alphaOp = data[D3DTSS_ALPHAOP];
        DWORD resultArg = data[D3DTSS_RESULTARG];
        bool resultIsTemp = resultArg == D3DTA_TEMP;
        unsigned colorMask = ArgMask(colorOp);
        unsigned alphaMask = ArgMask(alphaOp);
        DWORD c0 = (colorMask & 1) ? data[D3DTSS_COLORARG0] : 0;
        DWORD c1 = (colorMask & 2) ? data[D3DTSS_COLORARG1] : 0;
        DWORD c2 = (colorMask & 4) ? data[D3DTSS_COLORARG2] : 0;
        DWORD a0 = (alphaMask & 1) ? data[D3DTSS_ALPHAARG0] : 0;
        DWORD a1 = (alphaMask & 2) ? data[D3DTSS_ALPHAARG1] : 0;
        DWORD a2 = (alphaMask & 4) ? data[D3DTSS_ALPHAARG2] : 0;
        // The first stage's alpha comes from the diffuse when it has no operation and the colour goes to TEMP.
        if (i == 0 && resultIsTemp && alphaOp == D3DTOP_DISABLE) {
            alphaOp = D3DTOP_SELECTARG1;
            a0 = 0;
            a1 = D3DTA_DIFFUSE;
            a2 = 0;
        }
        // The last stage always writes to current.
        if (i + 1 == active) {
            resultIsTemp = false;
        }
        if (colorOp == D3DTOP_BUMPENVMAP || colorOp == D3DTOP_BUMPENVMAPLUMINANCE) {
            build->lightingUnimplemented = true;  // bump mapping through the fixed function: M4
        }
        key->ps[1 + i] = (colorOp & 31u) | ((alphaOp & 31u) << 8) | (resultIsTemp ? 0x8000u : 0u);
        key->ps[9 + i] = PackArg(c0) | (PackArg(c1) << 5) | (PackArg(c2) << 10) | (PackArg(a0) << 16) |
                         (PackArg(a1) << 21) | (PackArg(a2) << 26);
        if (state.stageStates[i][D3DTSS_TEXTURETRANSFORMFLAGS] & D3DTTFF_PROJECTED) {
            psFlags |= 1u << (16 + i);
        }
        build->textureStageMask |= 1u << i;
    }
    for (unsigned i = active; i < kFFStages; i++) {
        key->ps[1 + i] = D3DTOP_DISABLE;  // colour op DISABLE ends the chain in the shader
    }
    key->ps[0] = psFlags;
}

void BuildFFConstants(const DeviceState& state, const VertexFlags& vertex, FFConstants* c) {
    memset(c, 0, sizeof(*c));
    const DWORD* rs = state.renderStates;
    const D3DMATRIX& view = state.transforms[TransformSlot(D3DTS_VIEW)];
    const D3DMATRIX& projection = state.transforms[TransformSlot(D3DTS_PROJECTION)];
    const D3DMATRIX& world = state.transforms[TransformSlot(D3DTS_WORLDMATRIX(0))];
    D3DMATRIX worldView = MultiplyMatrices(world, view);
    D3DMATRIX worldViewProj = MultiplyMatrices(worldView, projection);
    CopyMatrix(worldView, &c->worldView);
    CopyMatrix(projection, &c->projection);
    CopyMatrix(worldViewProj, &c->worldViewProj);
    for (unsigned i = 0; i < kFFStages; i++) {
        CopyMatrix(state.transforms[TransformSlot((D3DTRANSFORMSTATETYPE)(D3DTS_TEXTURE0 + i))], &c->texMatrix[i]);
    }

    // Pre-transformed vertices: window coordinates to clip space for the viewport (DXVK's FFViewport). The half
    // pixel is applied in the vertex shader (halfPixel).
    const D3DVIEWPORT9& vp = state.viewport;
    bool zTest = rs[D3DRS_ZENABLE] != 0;
    float width = vp.Width ? (float)vp.Width : 1.0f;
    float height = vp.Height ? (float)vp.Height : 1.0f;
    c->halfPixel = {{1.0f / width, -1.0f / height, 0.0f, 0.0f}};
    c->viewportInverseExtent = {{2.0f / width, -2.0f / height, zTest ? 1.0f : 0.0f, 1.0f}};
    c->viewportInverseOffset = {{-(float)vp.X * (2.0f / width) - 1.0f, (float)vp.Y * (2.0f / height) + 1.0f, 0.0f, 0.0f}};

    Color(rs[D3DRS_TEXTUREFACTOR], &c->textureFactor);
    Color(rs[D3DRS_FOGCOLOR], &c->fogColor);
    float start = AsFloat(rs[D3DRS_FOGSTART]);
    float end = AsFloat(rs[D3DRS_FOGEND]);
    c->fogParams.v[0] = end != start ? 1.0f / (end - start) : 0.0f;
    c->fogParams.v[1] = end;
    c->fogParams.v[2] = AsFloat(rs[D3DRS_FOGDENSITY]);
    c->fogParams.v[3] = (float)(rs[D3DRS_ALPHAREF] & 0xff);
    for (unsigned i = 0; i < kFFStages; i++) {
        c->lodBias[i / 4].v[i % 4] = AsFloat(state.samplerStates[i][D3DSAMP_MIPMAPLODBIAS]);
        Color(state.stageStates[i][D3DTSS_CONSTANT], &c->stageConstant[i]);
    }
}

}  // namespace d3d9metal
