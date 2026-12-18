// Tests of the fixed-function pipeline key (macos/d3d9metal/ff_state.cpp), the thing that decides how many Metal
// pipelines exist: state that does not change the shader must not change the key, state that does must.
//
//   ffkeycheck
#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

#include "../d3d9metal/ff_state.h"
#include "../d3d9metal/vertex_layout.h"

#undef printf

using namespace d3d9metal;

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failures; \
            std::printf("  FAIL: " __VA_ARGS__); \
            std::printf("\n"); \
        } \
    } while (0)

static void Identity(D3DMATRIX* m) {
    memset(m, 0, sizeof(*m));
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

// The Direct3D 9 defaults the pipeline reads (ResetState in device.cpp, which needs a whole device).
static void Defaults(DeviceState* s) {
    *s = DeviceState();
    DWORD* rs = s->renderStates;
    rs[D3DRS_LIGHTING] = TRUE;
    rs[D3DRS_COLORVERTEX] = TRUE;
    rs[D3DRS_LOCALVIEWER] = TRUE;
    rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
    rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
    rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
    rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    for (unsigned i = 0; i < kTextureStages; i++) {
        DWORD* ts = s->stageStates[i];
        ts[D3DTSS_COLOROP] = i == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
        ts[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
        ts[D3DTSS_COLORARG2] = D3DTA_CURRENT;
        ts[D3DTSS_ALPHAOP] = i == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
        ts[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        ts[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        ts[D3DTSS_TEXCOORDINDEX] = i;
    }
    for (D3DMATRIX& m : s->transforms) Identity(&m);
}

static void Light(DeviceState* s, unsigned index, D3DLIGHTTYPE type, bool enabled) {
    LightEntry& e = s->lights[index];
    memset(&e.light, 0, sizeof(e.light));
    e.light.Type = type;
    e.light.Diffuse = {1, 1, 1, 1};
    e.light.Direction = {0, 0, 1};
    e.light.Range = 100.0f;
    e.light.Attenuation0 = 1.0f;
    e.light.Theta = 0.5f;
    e.light.Phi = 1.0f;
    e.defined = true;
    e.enabled = enabled;
    // The draw walks the enabled list (the device keeps it sorted).
    auto at = std::lower_bound(s->enabledLights.begin(), s->enabledLights.end(), (DWORD)index);
    bool listed = at != s->enabledLights.end() && *at == index;
    if (enabled && !listed) s->enabledLights.insert(at, (DWORD)index);
    if (!enabled && listed) s->enabledLights.erase(at);
}

struct Built {
    FFKey key;
    FFBuild build;
    FFConstants constants;
};

static Built Build(const DeviceState& s, DWORD fvf, unsigned textures = 1) {
    mtl::VertexLayout layout;
    VertexFlags flags;
    LayoutFromFVF(fvf, &layout, &flags);
    Built b;
    BuildFFKey(s, flags, textures, &b.key, &b.build);
    BuildFFConstants(s, flags, &b.constants);
    return b;
}

static bool SameKey(const FFKey& a, const FFKey& b) {
    return memcmp(&a, &b, sizeof(FFKey)) == 0;
}

static const DWORD kLitVertex = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1;

int main() {
    DeviceState s;
    Defaults(&s);
    Built base = Build(s, kLitVertex);

    // State that must not change the key.
    {
        DeviceState t = s;
        t.transforms[0]._11 = 3.0f;                                   // view
        t.transforms[1]._43 = 0.5f;                                   // projection (fog is off)
        t.material.Diffuse = {0.2f, 0.4f, 0.6f, 1.0f};
        t.material.Power = 20.0f;
        t.renderStates[D3DRS_AMBIENT] = 0xff102030;
        t.renderStates[D3DRS_TEXTUREFACTOR] = 0x80808080;
        t.renderStates[D3DRS_ALPHAREF] = 77;                          // alpha test is off
        t.renderStates[D3DRS_FOGCOLOR] = 0xffffffff;                  // fog is off
        t.renderStates[D3DRS_FOGVERTEXMODE] = D3DFOG_EXP;
        t.renderStates[D3DRS_FOGTABLEMODE] = D3DFOG_LINEAR;
        t.renderStates[D3DRS_RANGEFOGENABLE] = TRUE;
        t.renderStates[D3DRS_ZENABLE] = FALSE;
        t.renderStates[D3DRS_ALPHABLENDENABLE] = TRUE;
        t.renderStates[D3DRS_CULLMODE] = D3DCULL_CW;
        t.renderStates[D3DRS_DEPTHBIAS] = 0x3a83126f;
        t.renderStates[D3DRS_VERTEXBLEND] = D3DVBF_3WEIGHTS;           // the vertex has no weights
        // A stage beyond the chain's end is never read.
        t.stageStates[3][D3DTSS_COLOROP] = D3DTOP_ADD;
        t.stageStates[3][D3DTSS_TEXCOORDINDEX] = D3DTSS_TCI_CAMERASPACEPOSITION | 3;
        t.stageStates[3][D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_COUNT3 | D3DTTFF_PROJECTED;
        t.stageStates[1][D3DTSS_TEXCOORDINDEX] = D3DTSS_TCI_CAMERASPACENORMAL | 1;  // stage 1 is disabled
        t.stageStates[1][D3DTSS_COLORARG1] = D3DTA_TFACTOR;
        t.samplerStates[0][D3DSAMP_MINFILTER] = D3DTEXF_LINEAR;
        Built b = Build(t, kLitVertex);
        CHECK(SameKey(base.key, b.key), "unrelated state changed the key");
    }
    // Light colours and positions are constants, not key.
    {
        DeviceState t = s;
        Light(&t, 0, D3DLIGHT_POINT, true);
        DeviceState u = t;
        u.lights[0].light.Diffuse = {0.1f, 0.2f, 0.3f, 1.0f};
        u.lights[0].light.Position = {5, 6, 7};
        u.lights[0].light.Range = 3.0f;
        Built a = Build(t, kLitVertex), b = Build(u, kLitVertex);
        CHECK(SameKey(a.key, b.key), "light parameters changed the key");
        CHECK(memcmp(&a.constants, &b.constants, sizeof(FFConstants)) != 0, "light parameters did not reach the constants");
    }
    // The light count and types are data, not key: the shader stops at the first slot with type 0.
    {
        DeviceState t = s;
        Light(&t, 0, D3DLIGHT_POINT, true);
        Built one = Build(t, kLitVertex);
        Light(&t, 3, D3DLIGHT_SPOT, true);
        Built two = Build(t, kLitVertex);
        DeviceState u = s;
        Light(&u, 1, D3DLIGHT_DIRECTIONAL, true);
        Light(&u, 5, D3DLIGHT_DIRECTIONAL, true);
        Built other = Build(u, kLitVertex);
        CHECK(SameKey(base.key, one.key), "one light changed the key");
        CHECK(SameKey(one.key, two.key), "two lights changed the key");
        CHECK(SameKey(two.key, other.key), "light types or slots changed the key");
        CHECK(one.constants.lights[0].params0.v[0] == (float)D3DLIGHT_POINT && one.constants.lights[1].params0.v[0] == 0.0f,
              "one light: the list does not end after slot 0");
        CHECK(two.constants.lights[0].params0.v[0] != 0.0f && two.constants.lights[1].params0.v[0] != 0.0f &&
                  two.constants.lights[2].params0.v[0] == 0.0f,
              "two lights: slots 0 and 1 are not the only ones set");
        // A disabled light, and a light of an unknown type, are not in the list.
        DeviceState v = s;
        Light(&v, 0, D3DLIGHT_POINT, false);
        Light(&v, 1, (D3DLIGHTTYPE)9, true);
        Built none = Build(v, kLitVertex);
        CHECK(SameKey(none.key, base.key), "disabled or unknown lights changed the key");
        CHECK(none.constants.lights[0].params0.v[0] == 0.0f, "a disabled or unknown light is in the list");
        // At most eight.
        DeviceState w = s;
        for (unsigned i = 0; i < 12; i++) Light(&w, i, D3DLIGHT_POINT, true);
        Built many = Build(w, kLitVertex);
        CHECK(SameKey(many.key, base.key), "twelve lights changed the key");
        unsigned filled = 0;
        for (unsigned i = 0; i < FF_LIGHTS; i++) filled += many.constants.lights[i].params0.v[0] != 0.0f;
        CHECK(filled == FF_LIGHTS, "twelve lights fill %u slots", filled);
    }
    // Lighting off, or pre-transformed vertices, leave the light state out of the key.
    {
        DeviceState t = s;
        Light(&t, 0, D3DLIGHT_POINT, true);
        t.renderStates[D3DRS_LIGHTING] = FALSE;
        DeviceState u = s;
        u.renderStates[D3DRS_LIGHTING] = FALSE;
        CHECK(SameKey(Build(t, kLitVertex).key, Build(u, kLitVertex).key), "lights changed the key with lighting off");
        DeviceState v = s;
        Light(&v, 0, D3DLIGHT_POINT, true);
        DWORD tl = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
        CHECK(SameKey(Build(v, tl).key, Build(s, tl).key), "lights changed the key of a pre-transformed vertex");
    }
    // Material sources resolve against the vertex: a source the vertex cannot supply is the material.
    {
        DeviceState t = s;
        t.renderStates[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_COLOR1;
        DWORD withColor = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1;
        CHECK(!SameKey(Build(t, withColor).key, Build(s, withColor).key), "ambient source did not change the key");
        CHECK(SameKey(Build(t, kLitVertex).key, Build(s, kLitVertex).key), "a missing vertex colour changed the key");
        t.renderStates[D3DRS_COLORVERTEX] = FALSE;
        DeviceState u = s;
        u.renderStates[D3DRS_COLORVERTEX] = FALSE;
        CHECK(SameKey(Build(t, withColor).key, Build(u, withColor).key), "sources count with COLORVERTEX off");
    }
    // Vertex blending needs weights in the vertex.
    {
        DeviceState t = s;
        t.renderStates[D3DRS_VERTEXBLEND] = D3DVBF_3WEIGHTS;
        DWORD weighted = D3DFVF_XYZB3 | D3DFVF_NORMAL | D3DFVF_TEX1;
        Built b = Build(t, weighted);
        CHECK((b.key.vs[0] >> 24 & 1) == 1 && (b.key.vs[0] >> 25 & 3) == 3, "vertex blend key %08x", b.key.vs[0]);
        CHECK(SameKey(Build(s, weighted).key, Build(s, kLitVertex).key), "weights in the vertex alone changed the key");
        t.renderStates[D3DRS_VERTEXBLEND] = D3DVBF_2WEIGHTS;
        CHECK(!SameKey(b.key, Build(t, weighted).key), "weight count is not in the key");
        t.renderStates[D3DRS_VERTEXBLEND] = D3DVBF_TWEENING;
        CHECK(Build(t, weighted).build.tweenUnimplemented, "tweening is not flagged");
        // The blend matrices are world matrix i times the view.
        DeviceState u = s;
        u.renderStates[D3DRS_VERTEXBLEND] = D3DVBF_3WEIGHTS;
        u.transforms[TransformSlot(D3DTS_WORLDMATRIX(2))]._41 = 5.0f;
        u.transforms[TransformSlot(D3DTS_VIEW)]._42 = 7.0f;
        Built c = Build(u, weighted);
        CHECK(c.constants.blendWorldView[2].m[12] == 5.0f && c.constants.blendWorldView[2].m[13] == 7.0f,
              "blend matrix 2 translation %g %g", c.constants.blendWorldView[2].m[12], c.constants.blendWorldView[2].m[13]);
        CHECK(c.constants.blendWorldView[0].m[12] == 0.0f && c.constants.blendWorldView[0].m[13] == 7.0f, "blend matrix 0");
    }
    // Fog: depth from z for an orthographic projection, from w for a perspective one and for pre-transformed vertices.
    {
        DeviceState t = s;
        t.renderStates[D3DRS_FOGENABLE] = TRUE;
        t.renderStates[D3DRS_FOGTABLEMODE] = D3DFOG_LINEAR;
        D3DMATRIX& p = t.transforms[TransformSlot(D3DTS_PROJECTION)];
        memset(&p, 0, sizeof(p));
        p._11 = p._22 = 1.0f; p._33 = 1.25f; p._34 = 1.0f; p._43 = -0.25f;  // perspective, near 0.2 far 1
        CHECK(!(Build(t, kLitVertex).key.ps[0] & 16u), "perspective projection fogs by z");
        p._34 = 0.0f; p._44 = 1.0f; p._33 = 0.01f; p._43 = 0.0f;               // orthographic
        CHECK((Build(t, kLitVertex).key.ps[0] & 16u) != 0, "orthographic projection does not fog by z");
        CHECK(!(Build(t, D3DFVF_XYZRHW | D3DFVF_TEX1).key.ps[0] & 16u), "pre-transformed vertices fog by z");
        // Fog start equals fog end: a huge scale instead of a division by zero.
        t.renderStates[D3DRS_FOGSTART] = t.renderStates[D3DRS_FOGEND] = 0x40000000;
        CHECK(Build(t, kLitVertex).constants.fogParams.v[0] > 1e30f, "fog scale %g", Build(t, kLitVertex).constants.fogParams.v[0]);
    }
    // Texgen modes are in the key (and no longer unimplemented).
    {
        DeviceState t = s;
        t.stageStates[0][D3DTSS_TEXCOORDINDEX] = D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR;
        t.stageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_COUNT2;
        Built b = Build(t, kLitVertex);
        CHECK(((b.key.vs[1] >> 3) & 7) == 3, "reflection texgen not in the key");
        CHECK(!b.build.bumpUnimplemented, "texgen flagged unimplemented");
    }
    // The normal matrix is the inverse of the world-view.
    {
        DeviceState t = s;
        t.transforms[TransformSlot(D3DTS_WORLDMATRIX(0))]._11 = 2.0f;
        t.transforms[TransformSlot(D3DTS_VIEW)]._22 = 4.0f;
        Built b = Build(t, kLitVertex);
        CHECK(fabsf(b.constants.normalMatrix.m[0] - 0.5f) < 1e-6f && fabsf(b.constants.normalMatrix.m[5] - 0.25f) < 1e-6f,
              "normal matrix %g %g", b.constants.normalMatrix.m[0], b.constants.normalMatrix.m[5]);
        D3DMATRIX m, inverse, product;
        Identity(&m);
        m._11 = 0.6f; m._12 = 0.8f; m._21 = -0.8f; m._22 = 0.6f; m._41 = 3.0f; m._42 = -2.0f; m._43 = 1.0f;
        CHECK(InvertMatrix(m, &inverse), "rotation is singular");
        product = MultiplyMatrices(m, inverse);
        bool identity = true;
        for (int i = 0; i < 16; i++) identity &= fabsf((&product._11)[i] - ((i % 5) == 0 ? 1.0f : 0.0f)) < 1e-5f;
        CHECK(identity, "m * inverse(m) is not the identity");
        D3DMATRIX zero;
        memset(&zero, 0, sizeof(zero));
        CHECK(!InvertMatrix(zero, &inverse) && inverse._11 == 1.0f, "a singular matrix gives the identity");
    }
    // A sweep of plausible states: the number of distinct keys must stay small.
    {
        std::set<std::pair<uint64_t, uint64_t>> keys;
        const DWORD formats[] = {kLitVertex, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
                                 D3DFVF_XYZB3 | D3DFVF_NORMAL | D3DFVF_TEX1};
        unsigned states = 0;
        for (DWORD format : formats) {
            for (unsigned lights = 0; lights <= 5; lights++) {
                for (unsigned fog = 0; fog < 3; fog++) {
                    for (unsigned alpha = 0; alpha < 2; alpha++) {
                        for (unsigned op = 0; op < 3; op++) {
                            DeviceState t = s;
                            for (unsigned i = 0; i < lights; i++) {
                                Light(&t, i * 2, (D3DLIGHTTYPE)(1 + i % 3), true);
                                t.lights[i * 2].light.Position = {(float)i, 0, 0};
                                t.lights[i * 2].light.Diffuse = {0.1f * i, 1, 1, 1};
                            }
                            t.renderStates[D3DRS_FOGENABLE] = fog != 0;
                            t.renderStates[D3DRS_FOGTABLEMODE] = fog == 2 ? D3DFOG_LINEAR : D3DFOG_NONE;
                            t.renderStates[D3DRS_FOGSTART] = 0x41200000 + lights * 13;
                            t.renderStates[D3DRS_ALPHATESTENABLE] = alpha;
                            t.renderStates[D3DRS_ALPHAREF] = 1 + lights * 20;
                            t.renderStates[D3DRS_VERTEXBLEND] = format == formats[3] ? D3DVBF_3WEIGHTS : 0;
                            t.renderStates[D3DRS_TEXTUREFACTOR] = 0x01020304 * (1 + lights);
                            t.stageStates[0][D3DTSS_COLOROP] = op == 0 ? D3DTOP_MODULATE : op == 1 ? D3DTOP_SELECTARG1 : D3DTOP_ADD;
                            Built b = Build(t, format);
                            keys.insert({HashKey(b.key, true), HashKey(b.key, false)});
                            states++;
                        }
                    }
                }
            }
        }
        std::printf("  %u states, %zu distinct keys\n", states, keys.size());
        // 4 formats x 3 fog x 2 alpha test x 3 ops = 72. The light count, colour constants, alpha reference and fog
        // range add nothing.
        CHECK(keys.size() == 4 * 18, "%zu keys", keys.size());
    }
    std::printf("ffkeycheck: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
