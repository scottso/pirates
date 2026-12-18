// The fixed-function pipeline as one uber-shader, specialised by Metal function constants (the packed key of
// ff_shared.h, built in ff_state.cpp). Ported from DXVK's d3d9 fixed-function shaders (d3d9_fixed_function_vert.vert,
// d3d9_fixed_function_frag.glsl; zlib licence; Copyright (c) 2017 Philip Rebohle, 2019 Joshua Ashton, 2019 Robin Kertels, 2023 Jeffrey Ellison and the DXVK contributors; see LICENSES.md).
// The transform (world-view-projection, vertex blending and pre-transformed vertices), lighting with materials and
// vertex colours, texgen and texcoord transforms, the stage combiners, alpha test and fog. Not here: bump mapping
// (M4), vertex tweening, point sprites, clip planes.
#include <metal_stdlib>
#include "../ff_shared.h"
using namespace metal;

constant uint kWord0 [[function_constant(0)]];
constant uint kWord1 [[function_constant(1)]];
constant uint kWord2 [[function_constant(2)]];
constant uint kWord3 [[function_constant(3)]];
constant uint kWord4 [[function_constant(4)]];
constant uint kWord5 [[function_constant(5)]];
constant uint kWord6 [[function_constant(6)]];
constant uint kWord7 [[function_constant(7)]];
constant uint kWord8 [[function_constant(8)]];
constant uint kWord9 [[function_constant(9)]];
constant uint kWord10 [[function_constant(10)]];
constant uint kWord11 [[function_constant(11)]];
constant uint kWord12 [[function_constant(12)]];
constant uint kWord13 [[function_constant(13)]];
constant uint kWord14 [[function_constant(14)]];
constant uint kWord15 [[function_constant(15)]];
constant uint kWord16 [[function_constant(16)]];
constant uint kWord17 [[function_constant(17)]];
constant uint kWord18 [[function_constant(18)]];
constant uint kWord19 [[function_constant(19)]];
constant uint kWord20 [[function_constant(20)]];
constant uint kWord21 [[function_constant(21)]];
constant uint kWord22 [[function_constant(22)]];
constant uint kWord23 [[function_constant(23)]];
constant uint kWord24 [[function_constant(24)]];
constant uint kWord25 [[function_constant(25)]];
constant uint kWord26 [[function_constant(26)]];

// The vertex-side words (the key's vs[]) are function constants 0..9, the pixel-side ones (ps[]) 10..26.
#define VS_FLAGS kWord0
static inline uint vsStageWord(int i) {
    switch (i) {
        case 0: return kWord1;
        case 1: return kWord2;
        case 2: return kWord3;
        case 3: return kWord4;
        case 4: return kWord5;
        case 5: return kWord6;
        case 6: return kWord7;
        default: return kWord8;
    }
}
#define VS_DECL_MASK kWord9
#define PS_FLAGS kWord10
static inline uint psOpsWord(int i) {
    switch (i) {
        case 0: return kWord11;
        case 1: return kWord12;
        case 2: return kWord13;
        case 3: return kWord14;
        case 4: return kWord15;
        case 5: return kWord16;
        case 6: return kWord17;
        default: return kWord18;
    }
}
static inline uint psArgsWord(int i) {
    switch (i) {
        case 0: return kWord19;
        case 1: return kWord20;
        case 2: return kWord21;
        case 3: return kWord22;
        case 4: return kWord23;
        case 5: return kWord24;
        case 6: return kWord25;
        default: return kWord26;
    }
}

static inline uint bits(uint value, uint offset, uint count) {
    return (value >> offset) & ((1u << count) - 1u);
}

struct VertexIn {
    float4 position [[attribute(0)]];
    float4 normal [[attribute(1)]];
    float4 texcoord0 [[attribute(2)]];
    float4 texcoord1 [[attribute(3)]];
    float4 texcoord2 [[attribute(4)]];
    float4 texcoord3 [[attribute(5)]];
    float4 texcoord4 [[attribute(6)]];
    float4 texcoord5 [[attribute(7)]];
    float4 texcoord6 [[attribute(8)]];
    float4 texcoord7 [[attribute(9)]];
    float4 color0 [[attribute(10)]];
    float4 color1 [[attribute(11)]];
    float fog [[attribute(12)]];
    float4 blendWeight [[attribute(14)]];
    float4 blendIndices [[attribute(15)]];
};

// The interface every vertex and pixel shader of the backend shares, so that a translated programmable vertex shader
// pairs with this pixel shader and the reverse (member and user() names as sm1_translate's Sm1InterfaceMsl).
struct VertexOut {
    float4 position [[position]];
    float4 d0 [[user(d0)]];
    float4 d1 [[user(d1)]];
    float4 t0 [[user(t0)]];
    float4 t1 [[user(t1)]];
    float4 t2 [[user(t2)]];
    float4 t3 [[user(t3)]];
    float4 t4 [[user(t4)]];
    float4 t5 [[user(t5)]];
    float4 t6 [[user(t6)]];
    float4 t7 [[user(t7)]];
    float fog [[user(fog)]];
    float pts [[point_size]];
};
struct FragmentIn {
    float4 position [[position]];
    float4 d0 [[user(d0)]];
    float4 d1 [[user(d1)]];
    float4 t0 [[user(t0)]];
    float4 t1 [[user(t1)]];
    float4 t2 [[user(t2)]];
    float4 t3 [[user(t3)]];
    float4 t4 [[user(t4)]];
    float4 t5 [[user(t5)]];
    float4 t6 [[user(t6)]];
    float4 t7 [[user(t7)]];
    float fog [[user(fog)]];
};

static inline float4 loadTexcoord(thread const VertexIn& v, uint index) {
    switch (index) {
        case 0: return v.texcoord0;
        case 1: return v.texcoord1;
        case 2: return v.texcoord2;
        case 3: return v.texcoord3;
        case 4: return v.texcoord4;
        case 5: return v.texcoord5;
        case 6: return v.texcoord6;
        default: return v.texcoord7;
    }
}

// D3D9 fixed-function fog, vertex part: 'vertex' is the view-space position. The factor is 1 for no fog.
static inline float vertexFog(thread const VertexIn& v, float4 viewPos, constant FFConstants& c, bool posT) {
    bool hasSpecular = bits(VS_FLAGS, 2, 1) != 0;
    if (bits(VS_FLAGS, 3, 1) == 0) {
        return 1.0;
    }
    uint mode = bits(VS_FLAGS, 4, 2);
    float depth = bits(VS_FLAGS, 6, 1) != 0 ? length(viewPos.xyz)
                                            : (bits(VS_FLAGS, 7, 1) != 0 ? v.fog : abs(viewPos.z));
    float fogFactor;
    if (posT) {
        fogFactor = hasSpecular ? v.color1.w : 1.0;
    } else if (mode == 3u) {  // linear
        fogFactor = clamp((c.fogParams.y - depth) * c.fogParams.x, 0.0, 1.0);
    } else if (mode == 1u || mode == 2u) {
        fogFactor = depth * c.fogParams.z;
        if (mode == 2u) {
            fogFactor *= fogFactor;
        }
        fogFactor = exp(-fogFactor);
    } else {
        fogFactor = hasSpecular ? v.color1.w : 1.0;
    }
    return fogFactor;
}

// One texture stage's coordinates (transformTexCoord of DXVK's vertex shader). 'viewVertex' and 'normal' are in view
// space.
static inline float4 transformTexcoord(thread const VertexIn& v, int stage, float4 viewVertex, float3 normal,
                                       constant FFConstants& c, bool posT) {
    uint word = vsStageWord(stage);
    uint inputIndex = bits(word, 0, 3);
    uint tci = bits(word, 3, 3);
    uint flags = bits(word, 6, 3);
    bool projected = bits(word, 9, 1) != 0;
    uint texcoordCount = bits(VS_DECL_MASK, inputIndex * 3u, 3u);

    uint count = min(flags, 4u);
    bool applyTransform = flags > 1u && flags <= 4u;
    uint projIndex = count != 0u ? count - 1u : 4u;
    float4 transformed = float4(0.0);

    if (tci == 0u || tci > 4u) {
        transformed = loadTexcoord(v, inputIndex);
        if (texcoordCount < 4u) {
            // Metal fills a missing w with 1; Direct3D 9 expects 0.
            transformed.w = 0.0;
        }
        if (applyTransform && !posT) {
            // The first component after the last one the vertex has is padded to 1.
            if (texcoordCount >= 1u) {
                if (texcoordCount == 1u) transformed.y = 1.0;
                if (texcoordCount == 2u) transformed.z = 1.0;
                if (texcoordCount == 3u) transformed.w = 1.0;
            }
        } else if (texcoordCount != 0u && !applyTransform) {
            count = texcoordCount;
        }
        projIndex = count != 0u ? count - 1u : 4u;
    } else {
        if (tci == 1u) {  // camera-space normal
            transformed = float4(normal, 1.0);
        } else if (tci == 2u) {  // camera-space position
            transformed = viewVertex;
        } else if (tci == 3u) {  // camera-space reflection vector
            transformed = float4(reflect(normalize(viewVertex.xyz), normal), 1.0);
        } else {  // sphere map
            float3 reflection = reflect(normalize(viewVertex.xyz), normal);
            float m = length(reflection + float3(0.0, 0.0, 1.0)) * 2.0;
            transformed = float4(reflection.xy / m + 0.5, 0.0, 1.0);
        }
        if (tci != 4u && !applyTransform) {
            count = 3u;
            projIndex = 4u;
        }
    }
    if (applyTransform && !posT) {
        transformed = c.texMatrix[stage] * transformed;
    }
    float4 result = transformed;
    if (count < 1u) result.x = 0.0;
    if (count < 2u) result.y = 0.0;
    if (count < 3u) result.z = 0.0;
    if (count < 4u) result.w = 0.0;
    if (projected && projIndex < 4u) {
        result.w = transformed[projIndex];
    }
    return result;
}

// D3DMCS: 0 the material, 1 vertex colour 0, 2 vertex colour 1.
static inline float4 pickMaterial(uint source, float4 material, thread const VertexIn& v) {
    if (source == 1u) return v.color0;
    if (source == 2u) return v.color1;
    return material;
}

struct Lit {
    float4 diffuse;
    float4 specular;
};

// computeLighting of DXVK's vertex shader. 'viewPos' and 'normal' are in view space.
static inline Lit computeLighting(thread const VertexIn& v, float4 viewPos, float3 normal, constant FFConstants& c) {
    Lit result;
    result.diffuse = bits(VS_FLAGS, 1, 1) != 0 ? v.color0 : float4(1.0);
    result.specular = bits(VS_FLAGS, 2, 1) != 0 ? v.color1 : float4(0.0, 0.0, 0.0, 1.0);
    if (bits(VS_FLAGS, 8, 1) == 0) {
        return result;
    }
    const bool localViewer = bits(VS_FLAGS, 10, 1) != 0;
    const float power = c.materialEmissive.w;
    float4 diffuseValue = float4(0.0);
    float4 specularValue = float4(0.0);
    float4 ambientValue = float4(0.0);
    for (uint i = 0; i < FF_LIGHTS; i++) {
        constant FFLight& light = c.lights[i];
        const uint type = uint(light.params0.x);
        if (type == 0u) {
            break;  // the enabled lights fill the slots from 0; a zero type ends the list
        }
        const float range = light.params0.y;
        const float falloff = light.params0.z;
        const float theta = light.params0.w;
        const float phi = light.params1.w;

        float3 delta = light.position.xyz - viewPos.xyz;
        float dist = length(delta);
        float3 hitDir = -light.direction.xyz;
        float atten = 1.0;
        if (type != 3u) {
            // Range-based attenuation
            atten = fma(dist, light.params1.z, light.params1.y);
            atten = fma(dist, atten, light.params1.x);
            atten = 1.0 / atten;
            atten = fmin(atten, FLT_MAX);
            atten = dist > range ? 0.0 : atten;
            hitDir = normalize(delta);
        }
        if (type == 2u) {
            // Angle-based attenuation
            float rho = dot(-hitDir, light.direction.xyz);
            float spotAtten = (rho - phi) / (theta - phi);
            spotAtten = pow(spotAtten, falloff);
            spotAtten = rho > phi ? spotAtten : 0.0;
            spotAtten = rho <= theta ? spotAtten : 1.0;
            atten *= clamp(spotAtten, 0.0, 1.0);
        }
        // Ambient and diffuse
        float hitDot = clamp(dot(normal, hitDir), 0.0, 1.0);
        ambientValue += light.ambient * atten;
        diffuseValue += light.diffuse * (hitDot * atten);
        // Specular
        float3 mid = localViewer ? hitDir - normalize(viewPos.xyz) : hitDir - float3(0.0, 0.0, 1.0);
        float midDot = clamp(dot(normal, normalize(mid)), 0.0, 1.0);
        if (midDot > 0.0 && hitDot > 0.0) {
            specularValue += light.specular * (pow(midDot, power) * atten);
        }
    }
    float4 matDiffuse = pickMaterial(bits(VS_FLAGS, 12, 2), c.materialDiffuse, v);
    float4 matAmbient = pickMaterial(bits(VS_FLAGS, 14, 2), c.materialAmbient, v);
    float4 matSpecular = pickMaterial(bits(VS_FLAGS, 16, 2), c.materialSpecular, v);
    float4 matEmissive = pickMaterial(bits(VS_FLAGS, 18, 2), c.materialEmissive, v);
    float4 color0 = fma(matAmbient, c.globalAmbient, matEmissive);
    color0 = fma(matAmbient, ambientValue, color0);
    color0 = fma(matDiffuse, diffuseValue, color0);
    color0.a = matDiffuse.a;
    result.diffuse = saturate(color0);
    if (bits(VS_FLAGS, 11, 1) != 0) {
        result.specular = saturate(matSpecular * specularValue);
    }
    return result;
}

vertex VertexOut ffVertex(VertexIn in [[stage_in]], constant FFConstants& c [[buffer(18)]]) {
    VertexOut out;
    bool posT = bits(VS_FLAGS, 0, 1) != 0;
    float4 viewVertex = float4(0.0);
    float3 normal = in.normal.xyz;
    if (!posT) {
        if (bits(VS_FLAGS, 24, 1) != 0) {
            // Vertex blending: sum of the vertex through each world-view matrix, weighted; the last weight is what is
            // left of 1.
            const uint matrixCount = bits(VS_FLAGS, 25, 2);
            const bool indexed = bits(VS_FLAGS, 27, 1) != 0;
            float remaining = 1.0;
            float4 vtxSum = float4(0.0);
            float3 nrmSum = float3(0.0);
            for (uint i = 0; i <= matrixCount; i++) {
                uint index = indexed ? min(uint(rint(in.blendIndices[i])), uint(FF_BLEND_MATRICES - 1)) : i;
                float4x4 m = c.blendWorldView[index];
                float4 vtxResult = m * in.position;
                float3 nrmResult = float3x3(m[0].xyz, m[1].xyz, m[2].xyz) * normal;
                float weight = remaining;
                if (i < matrixCount) {
                    weight = in.blendWeight[i];
                    remaining -= weight;
                }
                vtxSum = fma(vtxResult, float4(weight), vtxSum);
                nrmSum = fma(nrmResult, float3(weight), nrmSum);
            }
            viewVertex = vtxSum;
            normal = nrmSum;
            out.position = c.projection * viewVertex;
        } else {
            out.position = c.worldViewProj * in.position;
            viewVertex = c.worldView * in.position;
            // The normal is a row vector times the inverse world-view (the columns of the Metal matrix are its rows).
            normal = normal * float3x3(c.normalMatrix[0].xyz, c.normalMatrix[1].xyz, c.normalMatrix[2].xyz);
        }
        if (bits(VS_FLAGS, 9, 1) != 0) {
            float lengthSquared = dot(normal, normal);
            if (lengthSquared > 0.0) {
                normal *= rsqrt(lengthSquared);
            }
        }
    } else {
        float4 t = in.position * c.viewportInverseExtent + c.viewportInverseOffset;
        float rhw = t.w == 0.0 ? 1.0 : 1.0 / t.w;
        t.xyz *= rhw;
        t.w = rhw;
        out.position = t;
        viewVertex = in.position;
    }
    out.t0 = transformTexcoord(in, 0, viewVertex, normal, c, posT);
    out.t1 = transformTexcoord(in, 1, viewVertex, normal, c, posT);
    out.t2 = transformTexcoord(in, 2, viewVertex, normal, c, posT);
    out.t3 = transformTexcoord(in, 3, viewVertex, normal, c, posT);
    out.t4 = transformTexcoord(in, 4, viewVertex, normal, c, posT);
    out.t5 = transformTexcoord(in, 5, viewVertex, normal, c, posT);
    out.t6 = transformTexcoord(in, 6, viewVertex, normal, c, posT);
    out.t7 = transformTexcoord(in, 7, viewVertex, normal, c, posT);
    Lit lit = computeLighting(in, viewVertex, normal, c);
    out.d0 = saturate(lit.diffuse);
    out.d1 = saturate(lit.specular);
    out.fog = saturate(vertexFog(in, viewVertex, c, posT));
    out.pts = 1.0;
    // Direct3D 9's pixel centres are on the integers: half a pixel to the right and down (the same shift the
    // translated vertex shaders apply).
    out.position.xy += c.halfPixel.xy * out.position.w;
    return out;
}

// ---- Pixel side --------------------------------------------------------------------------------------------------

// D3DTOP_* (the Direct3D values).
constant constexpr uint TOP_DISABLE = 1, TOP_SELECTARG1 = 2, TOP_SELECTARG2 = 3, TOP_MODULATE = 4, TOP_MODULATE2X = 5,
                        TOP_MODULATE4X = 6, TOP_ADD = 7, TOP_ADDSIGNED = 8, TOP_ADDSIGNED2X = 9, TOP_SUBTRACT = 10,
                        TOP_ADDSMOOTH = 11, TOP_BLENDDIFFUSEALPHA = 12, TOP_BLENDTEXTUREALPHA = 13,
                        TOP_BLENDFACTORALPHA = 14, TOP_BLENDTEXTUREALPHAPM = 15, TOP_BLENDCURRENTALPHA = 16,
                        TOP_PREMODULATE = 17, TOP_MODULATEALPHA_ADDCOLOR = 18, TOP_MODULATECOLOR_ADDALPHA = 19,
                        TOP_MODULATEINVALPHA_ADDCOLOR = 20, TOP_MODULATEINVCOLOR_ADDALPHA = 21, TOP_BUMPENVMAP = 22,
                        TOP_BUMPENVMAPLUMINANCE = 23, TOP_DOTPRODUCT3 = 24, TOP_MULTIPLYADD = 25, TOP_LERP = 26;
// Arguments as ff_state.cpp packs them: the selector in bits 0-2, complement 8, alpha replicate 16.
constant constexpr uint TA_DIFFUSE = 0, TA_CURRENT = 1, TA_TEXTURE = 2, TA_TFACTOR = 3, TA_SPECULAR = 4, TA_TEMP = 5,
                        TA_CONSTANT = 6;

struct StageArgs {
    uint arg0, arg1, arg2;
};
struct StageArgValues {
    float4 arg0, arg1, arg2;
};

struct StageState {
    float4 current;
    float4 temp;
    bool premodulateColor;
    bool premodulateAlpha;
};

static inline float4 readArg(uint arg, constant FFConstants& c, int stage, float4 diffuse, float4 specular,
                             float4 current, float4 temp, float4 textureVal, bool premodulate) {
    float4 reg = float4(1.0);
    switch (arg & 7u) {
        case TA_CONSTANT: reg = c.stageConstant[stage]; break;
        case TA_CURRENT: reg = premodulate ? current * textureVal : current; break;
        case TA_DIFFUSE: reg = diffuse; break;
        case TA_SPECULAR: reg = specular; break;
        case TA_TEMP: reg = temp; break;
        case TA_TEXTURE: reg = textureVal; break;
        case TA_TFACTOR: reg = c.textureFactor; break;
    }
    if ((arg & 8u) != 0u) reg = float4(1.0) - reg;
    if ((arg & 16u) != 0u) reg = reg.aaaa;
    return reg;
}

static inline float4 stageOp(uint op, float4 dst, StageArgValues a, float4 current, float4 textureVal, float4 diffuse,
                             constant FFConstants& c) {
    switch (op) {
        case TOP_SELECTARG1: return a.arg1;
        case TOP_SELECTARG2: return a.arg2;
        case TOP_MODULATE4X: return saturate(a.arg1 * a.arg2 * 4.0);
        case TOP_MODULATE2X: return saturate(a.arg1 * a.arg2 * 2.0);
        case TOP_MODULATE: return saturate(a.arg1 * a.arg2);
        case TOP_ADDSIGNED2X: return saturate(2.0 * (a.arg1 + (a.arg2 - float4(0.5))));
        case TOP_ADDSIGNED: return saturate(a.arg1 + (a.arg2 - float4(0.5)));
        case TOP_ADD: return saturate(a.arg1 + a.arg2);
        case TOP_SUBTRACT: return saturate(a.arg1 - a.arg2);
        case TOP_ADDSMOOTH: return saturate(fma(float4(1.0) - a.arg1, a.arg2, a.arg1));
        case TOP_BLENDDIFFUSEALPHA: return mix(a.arg2, a.arg1, diffuse.aaaa);
        case TOP_BLENDTEXTUREALPHA: return mix(a.arg2, a.arg1, textureVal.aaaa);
        case TOP_BLENDFACTORALPHA: return mix(a.arg2, a.arg1, c.textureFactor.aaaa);
        case TOP_BLENDTEXTUREALPHAPM: return saturate(fma(a.arg2, float4(1.0) - textureVal.aaaa, a.arg1));
        case TOP_BLENDCURRENTALPHA: return mix(a.arg2, a.arg1, current.aaaa);
        case TOP_PREMODULATE: return a.arg1;
        case TOP_MODULATEALPHA_ADDCOLOR: return saturate(fma(a.arg1.aaaa, a.arg2, a.arg1));
        case TOP_MODULATECOLOR_ADDALPHA: return saturate(fma(a.arg1, a.arg2, a.arg1.aaaa));
        case TOP_MODULATEINVALPHA_ADDCOLOR: return saturate(fma(float4(1.0) - a.arg1.aaaa, a.arg2, a.arg1));
        case TOP_MODULATEINVCOLOR_ADDALPHA: return saturate(fma(float4(1.0) - a.arg1, a.arg2, a.arg1.aaaa));
        case TOP_BUMPENVMAPLUMINANCE:
        case TOP_BUMPENVMAP: return dst;  // M4
        case TOP_DOTPRODUCT3: return saturate(float4(dot(a.arg1.rgb - float3(0.5), a.arg2.rgb - float3(0.5)) * 4.0));
        case TOP_MULTIPLYADD: return saturate(fma(a.arg1, a.arg2, a.arg0));
        case TOP_LERP: return mix(a.arg2, a.arg1, a.arg0);
        default: return dst;
    }
}


#define STAGE_SAMPLE(i)                                                                                           \
    case i: return t##i.sample(s##i, coord.xy, bias(c.lodBias[i / 4][i % 4] + ssBias));

static inline float4 sampleStage(int stage, float4 coord, bool projected, constant FFConstants& c, float ssBias,
                                 texture2d<float> t0, sampler s0, texture2d<float> t1, sampler s1,
                                 texture2d<float> t2, sampler s2, texture2d<float> t3, sampler s3,
                                 texture2d<float> t4, sampler s4, texture2d<float> t5, sampler s5,
                                 texture2d<float> t6, sampler s6, texture2d<float> t7, sampler s7) {
    if (projected) {
        coord /= coord.w;
    }
    switch (stage) {
        STAGE_SAMPLE(0)
        STAGE_SAMPLE(1)
        STAGE_SAMPLE(2)
        STAGE_SAMPLE(3)
        STAGE_SAMPLE(4)
        STAGE_SAMPLE(5)
        STAGE_SAMPLE(6)
        default: return t7.sample(s7, coord.xy, bias(c.lodBias[1][3] + ssBias));
    }
}

#define RUN_STAGE(i, coordVec)                                                                                    \
    if (!stopped) {                                                                                               \
        uint ops = psOpsWord(i);                                                                                  \
        uint args = psArgsWord(i);                                                                                \
        uint colorOp = bits(ops, 0, 5);                                                                           \
        uint alphaOp = bits(ops, 8, 5);                                                                           \
        if (colorOp == TOP_DISABLE) {                                                                             \
            stopped = true;                                                                                       \
        } else {                                                                                                  \
            bool storeToTemp = bits(ops, 15, 1) != 0;                                                             \
            float4 prev = storeToTemp ? state.temp : state.current;                                               \
            float4 next = prev;                                                                                   \
            bool projected = bits(PS_FLAGS, 16 + i, 1) != 0;                                                      \
            float4 textureVal = sampleStage(i, coordVec, projected, c, ssBias, t0, s0, t1, s1, t2, s2, t3, s3, t4, s4,    \
                                            t5, s5, t6, s6, t7, s7);                                              \
            uint ca0 = bits(args, 0, 5), ca1 = bits(args, 5, 5), ca2 = bits(args, 10, 5);                        \
            uint aa0 = bits(args, 16, 5), aa1 = bits(args, 21, 5), aa2 = bits(args, 26, 5);                       \
            bool fastPath = colorOp == alphaOp && ca0 == aa0 && ca1 == aa1 && ca2 == aa2 &&                      \
                            state.premodulateColor == state.premodulateAlpha;                                     \
            StageArgValues cv;                                                                                    \
            cv.arg0 = readArg(ca0, c, i, in.d0, in.d1, state.current, state.temp, textureVal,             \
                              state.premodulateColor);                                                            \
            cv.arg1 = readArg(ca1, c, i, in.d0, in.d1, state.current, state.temp, textureVal,             \
                              state.premodulateColor);                                                            \
            cv.arg2 = readArg(ca2, c, i, in.d0, in.d1, state.current, state.temp, textureVal,             \
                              state.premodulateColor);                                                            \
            if (fastPath || colorOp == TOP_DOTPRODUCT3) {                                                         \
                next = stageOp(colorOp, prev, cv, state.current, textureVal, in.d0, c);                       \
            } else {                                                                                              \
                next.rgb = stageOp(colorOp, prev, cv, state.current, textureVal, in.d0, c).rgb;               \
                if (alphaOp != TOP_DISABLE) {                                                                     \
                    StageArgValues av;                                                                            \
                    av.arg0 = readArg(aa0, c, i, in.d0, in.d1, state.current, state.temp, textureVal,     \
                                      state.premodulateAlpha);                                                    \
                    av.arg1 = readArg(aa1, c, i, in.d0, in.d1, state.current, state.temp, textureVal,     \
                                      state.premodulateAlpha);                                                    \
                    av.arg2 = readArg(aa2, c, i, in.d0, in.d1, state.current, state.temp, textureVal,     \
                                      state.premodulateAlpha);                                                    \
                    next.a = stageOp(alphaOp, prev, av, state.current, textureVal, in.d0, c).a;               \
                }                                                                                                 \
            }                                                                                                     \
            if (storeToTemp) {                                                                                    \
                state.temp = next;                                                                                \
            } else {                                                                                              \
                state.current = next;                                                                             \
            }                                                                                                     \
            state.premodulateColor = colorOp == TOP_PREMODULATE;                                                  \
            state.premodulateAlpha = alphaOp == TOP_PREMODULATE;                                                  \
        }                                                                                                         \
    }

static inline float3 pixelFog(float3 color, float vertexFogFactor, float4 position, constant FFConstants& c) {
    if (bits(PS_FLAGS, 1, 1) == 0) {
        return color;
    }
    uint mode = bits(PS_FLAGS, 2, 2);
    float depth = bits(PS_FLAGS, 4, 1) != 0 ? position.z : 1.0 / position.w;
    float fogFactor;
    if (mode == 3u) {
        fogFactor = (c.fogParams.y - depth) * c.fogParams.x;
    } else if (mode == 1u || mode == 2u) {
        fogFactor = depth * c.fogParams.z;
        if (mode == 2u) {
            fogFactor *= fogFactor;
        }
        fogFactor = exp(-fogFactor);
    } else {
        fogFactor = vertexFogFactor;
    }
    fogFactor = max(min(fogFactor, 1.0), 0.0);
    return mix(c.fogColor.rgb, color, fogFactor);
}

// The fragment function's body, for ffFragment and for ffFragmentSS (supersampling, below); ssBias is added to every
// texture sample's LOD bias (0 when not supersampling).
static inline float4 ffFragmentBody(FragmentIn in, constant FFConstants& c, float ssBias,
                                    texture2d<float> t0, texture2d<float> t1, texture2d<float> t2, texture2d<float> t3,
                                    texture2d<float> t4, texture2d<float> t5, texture2d<float> t6, texture2d<float> t7,
                                    sampler s0, sampler s1, sampler s2, sampler s3, sampler s4, sampler s5,
                                    sampler s6, sampler s7) {
    StageState state;
    state.current = in.d0;
    state.temp = float4(0.0);
    state.premodulateColor = false;
    state.premodulateAlpha = false;
    bool stopped = false;
    RUN_STAGE(0, in.t0)
    RUN_STAGE(1, in.t1)
    RUN_STAGE(2, in.t2)
    RUN_STAGE(3, in.t3)
    RUN_STAGE(4, in.t4)
    RUN_STAGE(5, in.t5)
    RUN_STAGE(6, in.t6)
    RUN_STAGE(7, in.t7)

    if (bits(PS_FLAGS, 0, 1) != 0) {
        state.current.rgb += in.d1.rgb;
    }
    state.current.rgb = pixelFog(state.current.rgb, in.fog, in.position, c);

    if (bits(PS_FLAGS, 11, 1) != 0) {
        uint compare = bits(PS_FLAGS, 8, 3);
        if (compare < 7u) {
            float alpha = rint(saturate(state.current.a) * 255.0);
            float reference = c.fogParams.w;
            bool pass;
            switch (compare) {
                case 0: pass = false; break;
                case 1: pass = alpha < reference; break;
                case 2: pass = alpha == reference; break;
                case 3: pass = alpha <= reference; break;
                case 4: pass = alpha > reference; break;
                case 5: pass = alpha != reference; break;
                default: pass = alpha >= reference; break;
            }
            if (bits(PS_FLAGS, 12, 1) != 0) {
                // Alpha-to-coverage (GREATER or GREATEREQUAL, no blending, a multisampled target): no discard; the
                // coverage ramps over about a pixel around the reference, so the cut stays at ALPHAREF.
                float a = saturate(state.current.a);
                float w = fwidth(a);
                // Where alpha is flat (no derivative) the ramp would give 0.5 on the reference: use the alpha test's own answer.
                state.current.a = w < 1e-5 ? (pass ? 1.0 : 0.0) : saturate((a - reference / 255.0) / w + 0.5);
            } else if (!pass) {
                discard_fragment();
            }
        }
    }
    return state.current;
}

fragment float4 ffFragment(FragmentIn in [[stage_in]], constant FFConstants& c [[buffer(18)]],
                           texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                           texture2d<float> t2 [[texture(2)]], texture2d<float> t3 [[texture(3)]],
                           texture2d<float> t4 [[texture(4)]], texture2d<float> t5 [[texture(5)]],
                           texture2d<float> t6 [[texture(6)]], texture2d<float> t7 [[texture(7)]],
                           sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]], sampler s2 [[sampler(2)]],
                           sampler s3 [[sampler(3)]], sampler s4 [[sampler(4)]], sampler s5 [[sampler(5)]],
                           sampler s6 [[sampler(6)]], sampler s7 [[sampler(7)]]) {
    return ffFragmentBody(in, c, 0.0, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7);
}

// Supersampling (PIRATES_D3D9METAL_SSAA, a multisampled pass only): the same shader run once per sample.
// sample_perspective inputs make the fragment function per-sample (they interpolate at the sample, not the pixel centre). PS_FLAGS bits 14-15 select the LOD bias (SsaaBias in pso_cache.h: -0.5, -1, -1.5).
struct FragmentInSS {
    float4 position [[position]];
    float4 d0 [[user(d0), sample_perspective]];
    float4 d1 [[user(d1), sample_perspective]];
    float4 t0 [[user(t0), sample_perspective]];
    float4 t1 [[user(t1), sample_perspective]];
    float4 t2 [[user(t2), sample_perspective]];
    float4 t3 [[user(t3), sample_perspective]];
    float4 t4 [[user(t4), sample_perspective]];
    float4 t5 [[user(t5), sample_perspective]];
    float4 t6 [[user(t6), sample_perspective]];
    float4 t7 [[user(t7), sample_perspective]];
    float fog [[user(fog), sample_perspective]];
};

fragment float4 ffFragmentSS(FragmentInSS ssIn [[stage_in]],
                             constant FFConstants& c [[buffer(18)]],
                             texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                             texture2d<float> t2 [[texture(2)]], texture2d<float> t3 [[texture(3)]],
                             texture2d<float> t4 [[texture(4)]], texture2d<float> t5 [[texture(5)]],
                             texture2d<float> t6 [[texture(6)]], texture2d<float> t7 [[texture(7)]],
                             sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]], sampler s2 [[sampler(2)]],
                             sampler s3 [[sampler(3)]], sampler s4 [[sampler(4)]], sampler s5 [[sampler(5)]],
                             sampler s6 [[sampler(6)]], sampler s7 [[sampler(7)]]) {
    FragmentIn in;
    in.position = ssIn.position;
    in.d0 = ssIn.d0;
    in.d1 = ssIn.d1;
    in.t0 = ssIn.t0;
    in.t1 = ssIn.t1;
    in.t2 = ssIn.t2;
    in.t3 = ssIn.t3;
    in.t4 = ssIn.t4;
    in.t5 = ssIn.t5;
    in.t6 = ssIn.t6;
    in.t7 = ssIn.t7;
    in.fog = ssIn.fog;
    uint selector = bits(PS_FLAGS, 14, 2);
    float ssBias = selector == 1u ? -0.5 : selector == 2u ? -1.0 : -1.5;
    return ffFragmentBody(in, c, ssBias, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7);
}
