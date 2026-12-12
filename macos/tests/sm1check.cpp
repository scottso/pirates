// Tests of the SM1.x translator (macos/d3d9metal/sm1_translate.cpp), macOS only.
//
//   sm1check [game folder]
//
//  1. every opcode and modifier: assemble a snippet with Wine's D3DXAssembleShader, translate, compile the MSL with
//     Metal (newLibraryWithSource, fast math off);
//  2. numeric checks on the GPU: each case renders one pixel through a translated pass-through vertex shader and the
//     translated pixel shader (or the other way round for vertex shader cases) and compares it with a value computed
//     here by hand. These run the real generated code; there is no CPU interpreter;
//  3. with a game folder (read only, nothing of it is copied anywhere): assemble and translate all of
//     Assets/Shaders/FX/DX9/*.vsh|*.psh, the vertex entry point of each Assets/Shaders/FX/**/*.fx and the effects'
//     inline "asm" pixel shaders, and compile the MSL. Skipped without a folder.
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <unistd.h>

#include "sm1check_mtl.h"

namespace fs = std::filesystem;

#undef printf

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, ...) \
    do { \
        ++g_checks; \
        if (!(cond)) { \
            ++g_failures; \
            std::printf("  FAIL: "); \
            std::printf(__VA_ARGS__); \
            std::printf("\n"); \
        } \
    } while (0)

static std::string BufferText(ID3DXBuffer* b) {
    if (!b) return "";
    std::string t((const char*)b->GetBufferPointer(), b->GetBufferSize());
    t.resize(strlen(t.c_str()));
    return t;
}

static bool Assemble(const std::string& text, std::vector<uint32_t>* out, std::string* error) {
    ID3DXBuffer *code = nullptr, *errors = nullptr;
    HRESULT hr = D3DXAssembleShader(text.c_str(), (UINT)text.size(), nullptr, nullptr, 0, &code, &errors);
    if (FAILED(hr) || !code) {
        *error = "assemble: " + BufferText(errors);
        if (errors) errors->Release();
        return false;
    }
    out->assign((const uint32_t*)code->GetBufferPointer(),
                (const uint32_t*)code->GetBufferPointer() + code->GetBufferSize() / 4);
    code->Release();
    if (errors) errors->Release();
    return true;
}

static bool Translate(const std::vector<uint32_t>& tokens, const Sm1Options& options, Sm1Result* result,
                      std::string* error) {
    return Sm1Translate(tokens.data(), tokens.size(), options, result, error);
}

// ---- 1. snippets ---------------------------------------------------------------------------------------------

struct Snippet {
    const char* name;
    const char* source;
};

static const Snippet kVsSnippets[] = {
    {"vs mov/add/sub/mul/mad", "vs_1_1\ndcl_position v0\ndcl_texcoord0 v1\nmov r0, v0\nadd r1, r0, v1\nmul r2, r1, c4\nmad r3, r2, c5, r1\nsub r4, r3, c6\nmov oPos, r4\n"},
    {"vs dp3 dp4 min max", "vs_1_1\ndcl_position v0\ndp3 r0.x, v0, c0\ndp4 r0.y, v0, c1\nmin r1, r0, c2\nmax r1.xy, r1, c3\nmov oPos, r1\n"},
    {"vs slt sge frc", "vs_1_1\ndcl_position v0\nslt r0, v0, c0\nsge r1, v0, c1\nfrc r2, v0\nadd r0, r0, r1\nadd oPos, r0, r2\n"},
    {"vs rcp rsq", "vs_1_1\ndcl_position v0\nrcp r0, v0.w\nrsq r1, v0.x\nmul oPos, r0, r1\n"},
    {"vs exp log expp logp", "vs_1_1\ndcl_position v0\nexp r0, v0.x\nlog r1, v0.y\nexpp r2, v0.z\nlogp r3, v0.w\nadd r0, r0, r1\nadd r2, r2, r3\nadd oPos, r0, r2\n"},
    {"vs lit dst", "vs_1_1\ndcl_position v0\nlit r0, v0\ndst r1, v0, c0\nadd oPos, r0, r1\n"},
    {"vs matrices", "vs_1_1\ndcl_position v0\nm4x4 r0, v0, c0\nm4x3 r1.xyz, v0, c4\nm3x4 r2, v0, c8\nm3x3 r3.xyz, v0, c12\nm3x2 r4.xy, v0, c16\nadd r0, r0, r1\nadd r0, r0, r2\nadd r0, r0, r3\nadd oPos, r0, r4\n"},
    {"vs outputs", "vs_1_1\ndcl_position v0\ndcl_color v1\ndcl_texcoord0 v2\nmov oPos, v0\nmov oD0, v1\nmov oD1, v1.wzyx\nmov oT0, v2\nmov oT1.xy, v2\nmov oT2, c0\nmov oT3, c1\nmov oT4, c2\nmov oT5, c3\nmov oT6, c4\nmov oT7, c5\nmov oFog, c6.x\nmov oPts, c6.y\n"},
    {"vs relative", "vs_1_1\ndcl_position v0\ndcl_color v1\nmov a0.x, v1.x\nmov r0, c[a0.x + 10]\nmov r1, c[a0.x]\nadd oPos, r0, r1\n"},
    {"vs def source modifiers", "vs_1_1\ndef c10, 0.5, -1, 2, 1000000.0\ndcl_position v0\nmov r0, -c10\nmov r1, c10.wzyx\nadd oPos, r0, r1\nadd oD0, -v0, c10\n"},
    {"vs nop and masks", "vs_1_1\ndcl_position v0\nnop\nmov r0, v0\nmov r0.yw, c0\nmov oPos.xyz, r0\nmov oPos.w, c1.x\n"},
    {"vs no dcl", "vs_1_1\nmov oPos, v0\nmov oD0, v3\n"},
};

static const Snippet kPsSnippets[] = {
    {"ps mov add sub mul mad", "ps_1_1\nmov r0, v0\nadd r1, r0, v1\nsub r1, r1, c0\nmul r1, r1, c1\nmad r0, r1, v0, c2\n"},
    {"ps dest shifts", "ps_1_1\nmul_x2 r0, v0, v1\nmul_x4 r1, v0, v1\nmul_d2 r0.rgb, r0, r1\nadd_x2 r1, r0, v0\nmov r0, r1\n"},
    {"ps sat", "ps_1_1\nadd_sat r0, v0, v1\nmul_sat r1, r0, c0\nmov_sat r0, r1\n"},
    {"ps source modifiers", "ps_1_1\nmov r0, v0_bias\nmov r1, -v0_bias\nadd r0, r0, v1_bx2\nadd r1, r1, -v1_bx2\nmul r0, r0, 1-v0\nmul r1, r1, v1_x2\nadd r0, r0, r1\n"},
    {"ps lrp cnd", "ps_1_1\nmov r0, v0\nlrp r1, v0, v1, c0\ncnd r0.rgb, r0.a, r1, c1\n+mov r0.a, c0.a\n"},
    {"ps cnd alpha only", "ps_1_1\nmov r0, v0\ncnd r0.a, r0.a, v1, c0\n"},
    {"ps dp3 dp4", "ps_1_1\ndp3 r0.rgb, v0_bx2, v1_bx2\ndp3_sat r1, v0, c0\nmad r0, r0, r1, c1\n"},
    {"ps co-issue", "ps_1_1\nmov r0.rgb, v0\n+mov r0.a, c0.a\nmul r1.rgb, c0, v1\n+add r1.a, r0.a, c0.a\nadd r0, r0, r1\n"},
    {"ps tex", "ps_1_1\ntex t0\ntex t1\nmul r0, t0, t1\n"},
    {"ps texcoord", "ps_1_1\ntexcoord t0\nmov r0, t0\n"},
    {"ps texkill", "ps_1_1\ntexkill t0\ntex t1\nmul r0, t1, v0\n"},
    {"ps texbem", "ps_1_1\ntex t0\ntexbem t1, t0\ntex t2\nadd r0, t1, t2\nmul r0.rgb, r0, v0\n+mov r0.a, v1.a\n"},
    {"ps texbeml", "ps_1_1\ntex t0\ntexbeml t1, t0\nmov r0, t1\n"},
    {"ps texture register arithmetic", "ps_1_1\ntex t0\ntex t1\ntex t2\ntex t3\nadd t0, t0, t1\nmul t2, t2, t3\nmad r0, t0, t2, c1\n"},
    {"ps def", "ps_1_1\ndef c0, 2.0, -2.0, 0.25, 0.75\ntex t0\nmul r0, t0, c0\nadd r0, r0, c1\n"},
};

static void TestSnippets(const char* label, const Snippet* snippets, size_t count) {
    std::printf("== 1. snippets: %s (%zu)\n", label, count);
    int ok = 0;
    for (size_t i = 0; i < count; ++i) {
        std::vector<uint32_t> tokens;
        std::string error;
        bool assembled = Assemble(snippets[i].source, &tokens, &error);
        CHECK(assembled, "%s: %s", snippets[i].name, error.c_str());
        if (!assembled) continue;
        Sm1Result result;
        bool translated = Translate(tokens, Sm1Options(), &result, &error);
        CHECK(translated, "%s: translate: %s", snippets[i].name, error.c_str());
        if (!translated) continue;
        bool compiled = MtlCompile(result.msl, result.stage == Sm1Stage::Pixel, &error);
        CHECK(compiled, "%s: Metal: %s\n%s", snippets[i].name, error.c_str(), result.msl.c_str());
        if (compiled) ++ok;
    }
    std::printf("  %d of %zu compiled\n", ok, count);
}

// Reflection and the unsupported cases
static void TestReflection() {
    std::printf("== 1b. reflection and errors\n");
    std::vector<uint32_t> tokens;
    std::string error;
    Sm1Result r;
    CHECK(Assemble("vs_1_1\ndcl_position v0\ndcl_normal v3\ndcl_color1 v7\ndef c9, 1,2,3,4\nmov r0, c9\nmov r1, c20\nmov r2, c21\nmov r3, c23\nmov oPos, v0\nmov oD0, v7\nmov oD1, v3\nmov oFog, c20.x\nmov oT2, r0\nmov oT5, r1\nadd oPts, r2, r3\n", &tokens, &error), "assemble: %s", error.c_str());
    CHECK(Translate(tokens, Sm1Options(), &r, &error), "translate: %s", error.c_str());
    CHECK(r.inputs.size() == 3 && r.inputs[0].reg == 0 && r.inputs[0].usage == 0 && r.inputs[1].reg == 3 &&
          r.inputs[1].usage == 3 && r.inputs[2].reg == 7 && r.inputs[2].usage == 10 && r.inputs[2].usageIndex == 1,
          "inputs");
    CHECK(r.constRanges.size() == 2 && r.constRanges[0].first == 20 && r.constRanges[0].count == 2 &&
          r.constRanges[1].first == 23 && r.constRanges[1].count == 1, "const ranges (%zu)", r.constRanges.size());
    CHECK(r.defs.size() == 1 && r.defs[0].reg == 9 && r.defs[0].value[2] == 3.0f, "defs");
    CHECK(r.writesFog && r.writesPts && r.writesD0 && r.writesD1 && r.texcoordOutMask == ((1u << 2) | (1u << 5)),
          "outputs");
    CHECK(Assemble("vs_1_1\ndcl_position v0\nmov a0.x, v0.x\nmov oPos, c[a0.x + 40]\n", &tokens, &error), "assemble");
    CHECK(Translate(tokens, Sm1Options(), &r, &error) && r.relativeConstants && r.constRanges.size() == 1 &&
          r.constRanges[0].first == 40 && r.constRanges[0].count == 216, "relative range");

    CHECK(Assemble("ps_1_1\ntex t0\ntexbem t1, t0\ntexkill t3\nmov r0, t1\n", &tokens, &error), "assemble: %s", error.c_str());
    CHECK(Translate(tokens, Sm1Options(), &r, &error), "translate: %s", error.c_str());
    CHECK(r.stage == Sm1Stage::Pixel && r.samplerMask == 3 && r.bumpMask == 2 && r.lumMask == 0 && r.usesTexkill &&
          r.coordMask == 0xB, "ps reflection: samplers %x bump %x coords %x", r.samplerMask, r.bumpMask, r.coordMask);

    // errors: garbage and unsupported versions
    uint32_t bad[] = {0x12345678, 0xFFFF};
    CHECK(!Sm1Translate(bad, 2, Sm1Options(), &r, &error) && !error.empty(), "bad version token is rejected");
    uint32_t vs20[] = {0xFFFE0200, 0xFFFF};
    CHECK(!Sm1Translate(vs20, 2, Sm1Options(), &r, &error), "vs_2_0 is rejected: %s", error.c_str());
    CHECK(!Sm1Translate(nullptr, 0, Sm1Options(), &r, &error), "empty is rejected");
}

// ---- 2. numeric checks on the GPU ----------------------------------------------------------------------------

static const char* kPassThroughVs =
    "vs_1_1\ndcl_position v0\nmov oPos, v0\nmov oT0, c0\nmov oT1, c1\nmov oT2, c2\nmov oT3, c3\nmov oD0, c4\nmov oD1, c5\nmov oFog, c6.x\n";

static const char* kPassThroughPs = "ps_1_1\nmov r0, v0\n";

struct Compiled {
    std::string msl, entry;
    uint32_t coordMask = 0;
    bool ok = false;
};

static Compiled Prepare(const char* source, const Sm1Options& options = Sm1Options()) {
    Compiled c;
    std::vector<uint32_t> tokens;
    std::string error;
    if (!Assemble(source, &tokens, &error)) {
        std::printf("  FAIL: %s\n%s\n", error.c_str(), source);
        ++g_failures;
        return c;
    }
    Sm1Result r;
    if (!Translate(tokens, options, &r, &error)) {
        std::printf("  FAIL: translate: %s\n%s\n", error.c_str(), source);
        ++g_failures;
        return c;
    }
    c.msl = r.msl;
    c.entry = r.entry;
    c.coordMask = r.coordMask;
    c.ok = true;
    return c;
}

static float Sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static void Set(float (&dst)[4], float x, float y, float z, float w) { dst[0] = x, dst[1] = y, dst[2] = z, dst[3] = w; }

static void SetDefaults(MtlDraw& d) {
    for (int i = 0; i < 4; ++i) Set(d.vsConst[i], 0.5f, 0.5f, 0.5f, 1.0f);   // t0..t3
    Set(d.vsConst[4], 0.2f, 0.4f, 0.6f, 0.8f);                                // oD0
    Set(d.vsConst[5], 0.9f, 0.1f, 0.5f, 0.3f);                                // oD1
    Set(d.vsConst[6], 1.0f, 0, 0, 0);                                         // fog
    Set(d.psConst[0], 0.25f, 0.5f, 0.75f, 1.0f);
    Set(d.psConst[1], 2.0f, -3.0f, 0.1f, -0.1f);
}

struct PsCase {
    const char* name;
    const char* source;
    float expected[4];          // before the output clamp
    std::function<void(MtlDraw&)> setup;
    bool discarded = false;
    Sm1SamplerType type = Sm1SamplerType::Tex2D;
};

static MtlTexture Tex(int stage, int w, int h, std::vector<float> rgba) {
    MtlTexture t;
    t.stage = stage, t.width = w, t.height = h;
    t.rgba = std::move(rgba);
    return t;
}

static void RunPsCase(const Compiled& vs, const PsCase& c) {
    Compiled ps = Prepare(c.source);
    if (!ps.ok) return;
    MtlDraw d;
    SetDefaults(d);
    d.vsSource = vs.msl, d.vsEntry = vs.entry, d.psSource = ps.msl, d.psEntry = ps.entry;
    if (c.setup) c.setup(d);
    d.psSpec = Sm1PixelSpec(d.psExtra, ps.coordMask);
    float out[4];
    bool discarded = false;
    std::string error;
    ++g_checks;
    if (!MtlDrawPixel(d, out, &discarded, &error)) {
        ++g_failures;
        std::printf("  FAIL: %s: %s\n", c.name, error.c_str());
        return;
    }
    // The shader built without the function constant (the draw state tested at run time) gives the same pixel, bit for bit
    float generic[4];
    bool genericDiscarded = false;
    d.specialised = false;
    ++g_checks;
    if (!MtlDrawPixel(d, generic, &genericDiscarded, &error) || genericDiscarded != discarded ||
        (!discarded && std::memcmp(out, generic, sizeof(out)) != 0)) {
        ++g_failures;
        std::printf("  FAIL: %s: the specialised shader (spec %04x) and the generic one differ: %s\n", c.name, d.psSpec, error.c_str());
        return;
    }
    if (discarded != c.discarded) {
        ++g_failures;
        std::printf("  FAIL: %s: %s\n", c.name, discarded ? "discarded" : "not discarded");
        return;
    }
    if (c.discarded) return;
    for (int i = 0; i < 4; ++i) {
        if (std::fabs(out[i] - Sat(c.expected[i])) > 2e-5f) {
            ++g_failures;
            std::printf("  FAIL: %s: got (%g, %g, %g, %g), expected (%g, %g, %g, %g)\n", c.name, out[0], out[1], out[2],
                        out[3], Sat(c.expected[0]), Sat(c.expected[1]), Sat(c.expected[2]), Sat(c.expected[3]));
            return;
        }
    }
}

static void SetTexCoord(MtlDraw& d, int stage, float x, float y, float z, float w) { Set(d.vsConst[stage], x, y, z, w); }

static void TestPixelShaders() {
    std::printf("== 2a. pixel shader numeric checks (GPU)\n");
    Compiled vs = Prepare(kPassThroughVs);
    if (!vs.ok) return;
    // v0 = (.2,.4,.6,.8), v1 = (.9,.1,.5,.3), c0 = (.25,.5,.75,1), c1 = (2,-3,.1,-.1) which a ps_1_x reads as (1,-1,.1,-.1)
    const float A[4] = {1, 0, 0, 1}, B[4] = {0, 1, 0, 1}, C[4] = {0, 0, 1, 1}, D[4] = {1, 1, 0, 1};
    auto bumpTextures = [&](MtlDraw& d, float sx, float sy) {
        d.textures.push_back(Tex(0, 1, 1, {sx, sy, 0.5f, 1}));
        d.textures.push_back(Tex(1, 2, 2, {A[0], A[1], A[2], A[3], B[0], B[1], B[2], B[3], C[0], C[1], C[2], C[3], D[0], D[1], D[2], D[3]}));
        SetTexCoord(d, 1, 0.25f, 0.25f, 0, 1);
    };
    const char* bem = "ps_1_1\ntex t0\ntexbem t1, t0\nmov r0, t1\n";
    std::vector<PsCase> cases = {
        {"mov v0", "ps_1_1\nmov r0, v0\n", {.2f, .4f, .6f, .8f}},
        {"mul_x2", "ps_1_1\nmul_x2 r0, v0, c0\n", {.1f, .4f, .9f, 1.6f}},
        {"mul_x4", "ps_1_1\nmul_x4 r0, v0, v1\n", {.72f, .16f, 1.2f, .96f}},
        {"mul_d2", "ps_1_1\nmul_d2 r0, v0, v1\n", {.09f, .02f, .15f, .12f}},
        {"constants clamp to [-1,1]", "ps_1_1\nadd r0, c1, c0\n", {1.25f, -.5f, .85f, .9f}},
        {"add", "ps_1_1\nadd r0, v0, v1\n", {1.1f, .5f, 1.1f, 1.1f}},
        {"sub", "ps_1_1\nsub r0, v1, v0\n", {.7f, -.3f, -.1f, -.5f}},
        {"mad", "ps_1_1\nmad r0, v0, v1, c0\n", {.43f, .54f, 1.05f, 1.24f}},
        {"bias", "ps_1_1\nmov r0, v0_bias\n", {-.3f, -.1f, .1f, .3f}},
        {"-bias", "ps_1_1\nmov r0, -v0_bias\n", {.3f, .1f, -.1f, -.3f}},
        {"bx2", "ps_1_1\nmov r0, v0_bx2\n", {-.6f, -.2f, .2f, .6f}},
        {"-bx2", "ps_1_1\nmov r0, -v0_bx2\n", {.6f, .2f, -.2f, -.6f}},
        {"comp", "ps_1_1\nmov r0, 1-v0\n", {.8f, .6f, .4f, .2f}},
        {"x2 source", "ps_1_1\nmov r0, v0_x2\n", {.4f, .8f, 1.2f, 1.6f}},
        {"sat is applied before a later bias (r1 = sat(2*v0))", "ps_1_1\nadd_sat r1, v0, v0\nmov r0, r1_bias\n", {-.1f, .3f, .5f, .5f}},
        {"lrp", "ps_1_1\nlrp r0, v0, v1, c0\n", {.38f, .34f, .6f, .44f}},
        {"cnd true (r0.a > 0.5)", "ps_1_1\nmov r0, v0\ncnd r0.rgb, r0.a, v1, c0\n", {.9f, .1f, .5f, .8f}},
        {"cnd false", "ps_1_1\nmov r0, v1\ncnd r0.rgb, r0.a, v0, c0\n", {.25f, .5f, .75f, .3f}},
        {"cnd at exactly 0.5 picks src2", "ps_1_1\ndef c2, 0.5, 0.5, 0.5, 0.5\nmov r0, c2\ncnd r0.rgb, r0.a, v0, v1\n", {.9f, .1f, .5f, .5f}},
        {"dp3 bx2 masked", "ps_1_1\ndp3 r0.rgb, v0_bx2, v0_bx2\n", {.44f, .44f, .44f, 0}},
        {"dp3_x2", "ps_1_1\ndp3_x2 r0, v0, v1\n", {1.04f, 1.04f, 1.04f, 1.04f}},
        {"co-issue", "ps_1_1\nmov r0.rgb, v0\n+mov r0.a, c0.a\n", {.2f, .4f, .6f, 1.f}},
        {"co-issue reads before the pair writes", "ps_1_1\nmov r0, v0\nmul r0.rgb, r0, c0\n+mov r0.a, r0.b\n", {.05f, .2f, .45f, .6f}},
        {"texkill discards (x < 0)", "ps_1_1\ntexkill t0\nmov r0, v0\n", {0, 0, 0, 0}, [](MtlDraw& d) { SetTexCoord(d, 0, -0.1f, 0.5f, 0.5f, 1); }, true},
        {"texkill discards (z < 0)", "ps_1_1\ntexkill t0\nmov r0, v0\n", {0, 0, 0, 0}, [](MtlDraw& d) { SetTexCoord(d, 0, 0.5f, 0.5f, -0.01f, 1); }, true},
        {"texkill ignores w", "ps_1_1\ntexkill t0\nmov r0, v0\n", {.2f, .4f, .6f, .8f}, [](MtlDraw& d) { SetTexCoord(d, 0, 0.5f, 0.5f, 0.5f, -1); }},
        {"texkill passes", "ps_1_1\ntexkill t0\nmov r0, v0\n", {.2f, .4f, .6f, .8f}},
        {"texcoord saturates, w = 1", "ps_1_1\ntexcoord t0\nmov r0, t0\n", {1, 0, .25f, 1}, [](MtlDraw& d) { SetTexCoord(d, 0, 1.5f, -0.5f, 0.25f, 7); }},
        {"tex", "ps_1_1\ntex t0\nmov r0, t0\n", {.1f, .2f, .3f, .4f}, [](MtlDraw& d) { d.textures.push_back(Tex(0, 1, 1, {.1f, .2f, .3f, .4f})); }},
        {"tex, modulate with colour", "ps_1_1\ntex t0\nmul r0, t0, v0\n", {.02f, .08f, .18f, .32f}, [](MtlDraw& d) { d.textures.push_back(Tex(0, 1, 1, {.1f, .2f, .3f, .4f})); }},
        {"tex unprojected", "ps_1_1\ntex t0\nmov r0, t0\n", {B[0], B[1], B[2], B[3]}, [&](MtlDraw& d) {
            d.textures.push_back(Tex(0, 2, 1, {A[0], A[1], A[2], A[3], B[0], B[1], B[2], B[3]}));
            SetTexCoord(d, 0, 0.8f, 0.5f, 0, 2); }},
        {"tex projected (D3DTTFF_PROJECTED)", "ps_1_1\ntex t0\nmov r0, t0\n", {A[0], A[1], A[2], A[3]}, [&](MtlDraw& d) {
            d.textures.push_back(Tex(0, 2, 1, {A[0], A[1], A[2], A[3], B[0], B[1], B[2], B[3]}));
            SetTexCoord(d, 0, 0.8f, 0.5f, 0, 2);
            d.psExtra.misc[2] = 1; }},
        {"texbem M00", bem, {B[0], B[1], B[2], B[3]}, [&](MtlDraw& d) { bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][0] = 0.5f; }},
        {"texbem M10", bem, {B[0], B[1], B[2], B[3]}, [&](MtlDraw& d) { bumpTextures(d, 0, 1); d.psExtra.bumpMat[1][2] = 0.5f; }},
        {"texbem M01", bem, {C[0], C[1], C[2], C[3]}, [&](MtlDraw& d) { bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][1] = 0.5f; }},
        {"texbem M11", bem, {C[0], C[1], C[2], C[3]}, [&](MtlDraw& d) { bumpTextures(d, 0, 1); d.psExtra.bumpMat[1][3] = 0.5f; }},
        {"texbem M00 + M11", bem, {D[0], D[1], D[2], D[3]}, [&](MtlDraw& d) { bumpTextures(d, 1, 1); d.psExtra.bumpMat[1][0] = 0.5f; d.psExtra.bumpMat[1][3] = 0.5f; }},
        {"texbem, M10 does not act on x", bem, {A[0], A[1], A[2], A[3]}, [&](MtlDraw& d) { bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][2] = 0.5f; }},
        {"texbeml scale 1 (z = .5)", "ps_1_1\ntex t0\ntexbeml t1, t0\nmov r0, t1\n", {0, .5f, 0, .5f}, [&](MtlDraw& d) {
            bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][0] = 0.5f; d.psExtra.bumpLum[1][0] = 1; d.psExtra.bumpLum[1][1] = 0; }},
        {"texbeml scale 2 saturates", "ps_1_1\ntex t0\ntexbeml t1, t0\nmov r0, t1\n", {0, 1, 0, 1}, [&](MtlDraw& d) {
            bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][0] = 0.5f; d.psExtra.bumpLum[1][0] = 2; d.psExtra.bumpLum[1][1] = 0; }},
        {"texbeml offset", "ps_1_1\ntex t0\ntexbeml t1, t0\nmov r0, t1\n", {0, .75f, 0, .75f}, [&](MtlDraw& d) {
            bumpTextures(d, 1, 0); d.psExtra.bumpMat[1][0] = 0.5f; d.psExtra.bumpLum[1][0] = 0.5f; d.psExtra.bumpLum[1][1] = 0.5f; }},
        {"alpha test GREATER fails at equal", "ps_1_1\nmov r0, v0\n", {0, 0, 0, 0}, [](MtlDraw& d) { d.psExtra.misc[0] = 5; d.psExtra.misc[1] = 204; }, true},
        {"alpha test GREATEREQUAL passes at equal", "ps_1_1\nmov r0, v0\n", {.2f, .4f, .6f, .8f}, [](MtlDraw& d) { d.psExtra.misc[0] = 7; d.psExtra.misc[1] = 204; }},
        {"alpha test LESS fails", "ps_1_1\nmov r0, v0\n", {0, 0, 0, 0}, [](MtlDraw& d) { d.psExtra.misc[0] = 2; d.psExtra.misc[1] = 100; }, true},
        {"vertex fog (factor .25)", "ps_1_1\nmov r0, v0\n", {.25f * .2f + .75f * 1.f, .25f * .4f, .25f * .6f, .8f}, [](MtlDraw& d) {
            Set(d.vsConst[6], 0.25f, 0, 0, 0); Set(d.psExtra.fogColor, 1, 0, 0, 0); Set(d.psExtra.fogParams, 0, 1, 0, 1); }},
        {"linear table fog", "ps_1_1\nmov r0, v0\n", {.5f * .2f + .5f, .5f * .4f, .5f * .6f, .8f}, [](MtlDraw& d) {
            Set(d.psExtra.fogColor, 1, 0, 0, 0); Set(d.psExtra.fogParams, 0.5f, 0.5f + 1e9f, 0, 4); }},
        // misc[3] 0: the depth is w (the case's vertices have w = 1): (3 - 1) / (3 - -1)
        {"linear table fog by w", "ps_1_1\nmov r0, v0\n", {.5f * .2f + .5f, .5f * .4f, .5f * .6f, .8f}, [](MtlDraw& d) {
            Set(d.psExtra.fogColor, 1, 0, 0, 0); Set(d.psExtra.fogParams, -1, 3, 0, 4); }},
    };
    // the linear fog case needs z = 0: (end - 0) / (end - start) with start 0.5, end huge is ~1; use start = -1, end = 1
    for (PsCase& c : cases)
        if (std::strcmp(c.name, "linear table fog") == 0)
            c.setup = [](MtlDraw& d) { Set(d.psExtra.fogColor, 1, 0, 0, 0); Set(d.psExtra.fogParams, -1, 1, 0, 4); d.psExtra.misc[3] = 1; };
    for (const PsCase& c : cases) RunPsCase(vs, c);
    std::printf("  %zu cases\n", cases.size());
}

// The draw state as the function constant: every state of fog, alpha test and projection gives the generic shader's pixel
// bit for bit, and states that cannot matter share a value
static void TestPixelSpec() {
    std::printf("== 2a. pixel shader specialisation (function constant)\n");
    Compiled vs = Prepare(kPassThroughVs);
    Compiled ps = Prepare("ps_1_1\ntex t0\nmul r0, t0, v0\n");
    if (!vs.ok || !ps.ok) return;
    CHECK(ps.coordMask == 1, "tex t0 reads t0's coordinates only (mask %u)", ps.coordMask);
    Sm1PsExtra e;
    std::memset(&e, 0, sizeof(e));
    CHECK(Sm1PixelSpec(e, 0xff) == 0, "no state is spec 0");
    e.misc[0] = 8;
    CHECK(Sm1PixelSpec(e, 0xff) == 0, "alpha test ALWAYS is no test");
    e.misc[0] = 5, e.misc[1] = 17;
    CHECK(Sm1PixelSpec(e, 0xff) == 5u << 8, "alpha function is in bits 8-11, the reference is not in it");
    e.misc[1] = 99;
    CHECK(Sm1PixelSpec(e, 0xff) == 5u << 8, "alpha reference changes nothing");
    std::memset(&e, 0, sizeof(e));
    e.misc[2] = 0xff;
    CHECK(Sm1PixelSpec(e, 0x3) == 3, "projected stages the shader reads: 0xff & 0x3 = 3");
    CHECK(Sm1PixelSpec(e, 0) == 0, "no stage read: projection does not matter");
    e.fogParams[3] = 1, e.misc[3] = 1;
    CHECK(Sm1PixelSpec(e, 0) == 1u << 12, "vertex fog takes no depth (z flag dropped)");
    e.fogParams[3] = 3, e.misc[3] = 0;
    CHECK(Sm1PixelSpec(e, 0) == 3u << 12, "exp2 fog by w");
    e.misc[3] = 1;
    CHECK(Sm1PixelSpec(e, 0) == (3u << 12 | 1u << 15), "exp2 fog by z");
    e.fogParams[3] = 0;
    CHECK(Sm1PixelSpec(e, 0) == 0, "no fog: depth rule dropped");
    int cases = 0;
    for (uint32_t fog = 0; fog <= 4; ++fog) {
        for (uint32_t fogZ = 0; fogZ <= 1; ++fogZ) {
            for (uint32_t alpha = 0; alpha <= 8; ++alpha) {
                for (uint32_t proj = 0; proj <= 1; ++proj) {
                    if (alpha % 3 != 0 && (fog != 0 || proj != 0)) continue;   // thin the matrix: alpha functions on their own
                    MtlDraw d;
                    SetDefaults(d);
                    d.vsSource = vs.msl, d.vsEntry = vs.entry, d.psSource = ps.msl, d.psEntry = ps.entry;
                    d.textures.push_back(Tex(0, 2, 1, {.5f, .25f, .75f, .5f, .1f, .2f, .3f, .9f}));   // texel 0 alpha * v0 alpha (.8) = 102 / 255
                    Set(d.vsConst[0], 0.5f, 0.25f, 0.5f, 2.0f);   // t0: x .5 picks texel 1, projected (x / w = .25) texel 0
                    d.psExtra.misc[0] = alpha, d.psExtra.misc[1] = 100 + alpha * 3 % 7;
                    d.psExtra.misc[2] = proj, d.psExtra.misc[3] = fogZ;
                    Set(d.psExtra.fogColor, 1, 0.5f, 0, 0);
                    Set(d.psExtra.fogParams, -1, 3, 0.4f, (float)fog);
                    float out[4], generic[4];
                    bool discarded = false, genericDiscarded = false;
                    std::string error;
                    d.psSpec = Sm1PixelSpec(d.psExtra, ps.coordMask);
                    bool a = MtlDrawPixel(d, out, &discarded, &error);
                    d.specialised = false;
                    bool b = MtlDrawPixel(d, generic, &genericDiscarded, &error);
                    ++g_checks, ++cases;
                    if (!a || !b || discarded != genericDiscarded || (!discarded && std::memcmp(out, generic, sizeof(out)) != 0)) {
                        ++g_failures;
                        std::printf("  FAIL: fog %u z %u alpha %u projected %u (spec %04x): specialised and generic differ: %s\n", fog,
                                    fogZ, alpha, proj, d.psSpec, error.c_str());
                    }
                }
            }
        }
    }
    std::printf("  %d states, specialised against generic\n", cases);
}

struct VsCase {
    const char* name;
    const char* body;   // between "dcl_position v0 / mov oPos, v0" and "mov oD0, r0"
    float expected[4];  // r0 before the output clamp
};

static void TestVertexShaders() {
    std::printf("== 2b. vertex shader numeric checks (GPU)\n");
    Compiled ps = Prepare(kPassThroughPs);
    if (!ps.ok) return;
    const float fmax = 3.4028235e38f;
    (void)fmax;
    std::vector<VsCase> cases = {
        {"mov", "mov r0, c10\n", {.5f, .25f, 2, 4}},
        {"add", "add r0, c10, c11\n", {.625f, -.25f, 2.75f, 5}},
        {"sub", "sub r0, c10, c11\n", {.375f, .75f, 1.25f, 3}},
        {"mul", "mul r0, c10, c11\n", {.0625f, -.125f, 1.5f, 4}},
        {"mad", "mad r0, c10, c11, c11\n", {.1875f, -.625f, 2.25f, 5}},
        {"dp3", "dp3 r0, c10, c11\n", {1.4375f, 1.4375f, 1.4375f, 1.4375f}},
        {"dp4", "dp4 r0, c15, c11\n", {.75f, .75f, .75f, .75f}},
        {"min", "min r0, c10, c11\n", {.125f, -.5f, .75f, 1}},
        {"max", "max r0, c10, c11\n", {.5f, .25f, 2, 4}},
        {"slt", "slt r0, c10, c15\n", {0, 1, 0, 0}},
        {"sge", "sge r0, c10, c15\n", {1, 0, 1, 1}},
        {"frc", "frc r0, c11\n", {.125f, .5f, .75f, 0}},
        {"neg", "mov r0, -c11\n", {-.125f, .5f, -.75f, -1}},
        {"swizzle", "mov r0, c10.wzyx\n", {4, 2, .25f, .5f}},
        {"write mask (component-wise, no compaction)", "mov r0, c12\nmov r0.yz, c10\n", {0, .25f, 2, 0}},
        {"rcp", "rcp r0, c10.z\n", {.5f, .5f, .5f, .5f}},
        {"rcp(0) is FLT_MAX, not infinity (x - x = 0)", "rcp r1, c12.x\nadd r0, r1, -r1\nadd r0, r0, c10.x\n", {.5f, .5f, .5f, .5f}},
        {"rsq uses |x|", "rsq r0, c13.x\n", {.5f, .5f, .5f, .5f}},
        {"rsq(0) is FLT_MAX", "rsq r1, c12.x\nadd r0, r1, -r1\nadd r0, r0, c10.x\n", {.5f, .5f, .5f, .5f}},
        {"exp", "exp r0, c11.y\n", {.70710678f, .70710678f, .70710678f, .70710678f}},
        {"exp overflow is FLT_MAX", "exp r1, c13.y\nadd r0, r1, -r1\nadd r0, r0, c10.x\n", {.5f, .5f, .5f, .5f}},
        {"log", "log r0, c10.z\n", {1, 1, 1, 1}},
        {"log uses |x|", "log r0, c13.x\n", {2, 2, 2, 2}},
        {"log(0) is -FLT_MAX", "log r1, c12.x\nadd r0, r1, -r1\nadd r0, r0, c10.x\n", {.5f, .5f, .5f, .5f}},
        {"logp", "logp r0, c10.w\n", {2, 2, 2, 2}},
        {"expp", "expp r0, c11.y\n", {.5f, .5f, .70710678f, 1}},
        {"lit", "lit r0, c14\n", {1, .5f, .64f, 1}},
        {"lit, negative n.l", "lit r0, c13\n", {1, 0, 0, 1}},
        {"dst", "dst r0, c15, c11\n", {1, -.25f, .25f, 1}},
        {"m4x4", "m4x4 r0, c10, c20\n", {.05f, .05f, .2f, .675f}},
        {"m4x3", "mov r0, c12\nm4x3 r0.xyz, c10, c20\n", {.05f, .05f, .2f, 0}},
        {"m3x4", "m3x4 r0, c10, c20\n", {.05f, .05f, .2f, .275f}},
        {"m3x3", "mov r0, c12\nm3x3 r0.xyz, c10, c20\n", {.05f, .05f, .2f, 0}},
        {"m3x2", "mov r0, c12\nm3x2 r0.xy, c10, c20\n", {.05f, .05f, 0, 0}},
        {"a0 floors, relative c[a0.x + n]", "mov a0.x, c16.x\nmov r0, c[a0.x + 20]\n", {0, .2f, 0, 0}},
        {"relative address out of range reads zero", "mov a0.x, c16.y\nmov r0, c[a0.x + 20]\n", {0, 0, 0, 0}},
        {"relative address, negative (a0 = floor(-1.5) = -2 -> c20)", "mov a0.x, c16.z\nmov r0, c[a0.x + 22]\n", {.1f, 0, 0, 0}},
    };
    int index = 0;
    for (const VsCase& c : cases) {
        std::string source = std::string("vs_1_1\ndcl_position v0\nmov oPos, v0\n") + c.body + "mov oD0, r0\n";
        Compiled vs = Prepare(source.c_str());
        if (!vs.ok) continue;
        MtlDraw d;
        SetDefaults(d);
        Set(d.vsConst[10], .5f, .25f, 2, 4);
        Set(d.vsConst[11], .125f, -.5f, .75f, 1);
        Set(d.vsConst[12], 0, 0, 0, 0);
        Set(d.vsConst[13], -4, 200, 0, 0);
        Set(d.vsConst[14], .5f, .8f, 0, 2);
        Set(d.vsConst[15], .5f, .5f, .25f, .75f);
        Set(d.vsConst[16], 1.7f, 300, -1.5f, 0);
        Set(d.vsConst[20], .1f, 0, 0, 0);
        Set(d.vsConst[21], 0, .2f, 0, 0);
        Set(d.vsConst[22], 0, 0, .1f, 0);
        Set(d.vsConst[23], .1f, .1f, .1f, .1f);
        d.vsSource = vs.msl, d.vsEntry = vs.entry, d.psSource = ps.msl, d.psEntry = ps.entry;
        float out[4];
        bool discarded;
        std::string error;
        ++g_checks;
        ++index;
        if (!MtlDrawPixel(d, out, &discarded, &error) || discarded) {
            ++g_failures;
            std::printf("  FAIL: %s: %s\n", c.name, error.c_str());
            continue;
        }
        for (int i = 0; i < 4; ++i) {
            if (std::fabs(out[i] - Sat(c.expected[i])) > 2e-5f) {
                ++g_failures;
                std::printf("  FAIL: %s: got (%g, %g, %g, %g), expected (%g, %g, %g, %g)\n", c.name, out[0], out[1],
                            out[2], out[3], Sat(c.expected[0]), Sat(c.expected[1]), Sat(c.expected[2]),
                            Sat(c.expected[3]));
                break;
            }
        }
    }
    std::printf("  %zu cases\n", cases.size());
}

// ---- 3. the game's shaders ----------------------------------------------------------------------------------

static std::string Lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static std::string WindowsPath(const fs::path& path, const fs::path& root) {
    std::string relative = fs::relative(path, root).string();
    std::replace(relative.begin(), relative.end(), '/', '\\');
    return relative;
}

static std::vector<fs::path> FindFiles(const fs::path& dir, const char* ext1, const char* ext2) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string e = Lower(it->path().extension().string());
        if (it->is_regular_file() && (e == ext1 || (ext2 && e == ext2))) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

static int g_gamePass = 0, g_gameFail = 0, g_gameSkip = 0, g_gameStates = 0;

// One of the game's pixel shaders drawn in a spread of fog, alpha test and projection states, as the device builds it
// (function constant) and without: the same pixel bit for bit. The inputs are fixed pseudo-random values.
static bool GamePixelStates(const std::string& name, const Sm1Result& r, std::string* error) {
    static Compiled vs = Prepare(kPassThroughVs);
    if (!vs.ok) return false;
    struct State { uint32_t fog, fogZ, alpha, proj; };
    static const State states[] = {{0, 0, 0, 0}, {0, 0, 0, 0xff}, {1, 0, 0, 0}, {2, 0, 0, 0}, {2, 1, 0, 0}, {3, 1, 0, 0}, {3, 0, 0, 0xff},
                                   {4, 0, 0, 0}, {4, 1, 0, 0xff}, {0, 0, 1, 0}, {0, 0, 2, 0}, {0, 0, 3, 0}, {0, 0, 4, 0}, {0, 0, 5, 0},
                                   {0, 0, 6, 0}, {0, 0, 7, 0}, {0, 0, 8, 0}, {3, 1, 7, 0xff}};
    uint32_t seed = 12345;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
    for (const State& s : states) {
        MtlDraw d;
        SetDefaults(d);
        d.vsSource = vs.msl, d.vsEntry = vs.entry, d.psSource = r.msl, d.psEntry = r.entry;
        for (int i = 0; i < 8; ++i) Set(d.vsConst[i < 4 ? i : 8 + i], rnd(), rnd(), rnd(), 0.5f + rnd());
        for (int i = 0; i < 8; ++i) Set(d.psConst[i], rnd(), rnd(), rnd(), rnd());
        for (int i = 0; i < 8; ++i) Set(d.psExtra.bumpMat[i], rnd() - .5f, rnd() - .5f, rnd() - .5f, rnd() - .5f);
        for (int i = 0; i < 8; ++i) d.psExtra.bumpLum[i][0] = rnd() * 2, d.psExtra.bumpLum[i][1] = rnd() - .5f;
        for (int stage = 0; stage < 8; ++stage) {
            if (r.samplerMask >> stage & 1) d.textures.push_back(Tex(stage, 2, 2, {rnd(), rnd(), rnd(), rnd(), rnd(), rnd(), rnd(), rnd(),
                                                                              rnd(), rnd(), rnd(), rnd(), rnd(), rnd(), rnd(), rnd()}));
        }
        d.psExtra.misc[0] = s.alpha, d.psExtra.misc[1] = 100, d.psExtra.misc[2] = s.proj, d.psExtra.misc[3] = s.fogZ;
        Set(d.psExtra.fogColor, 0.8f, 0.3f, 0.1f, 0);
        Set(d.psExtra.fogParams, -1, 3, 0.3f, (float)s.fog);
        d.psSpec = Sm1PixelSpec(d.psExtra, r.coordMask);
        float out[4], generic[4];
        bool discarded = false, genericDiscarded = false;
        if (!MtlDrawPixel(d, out, &discarded, error)) return false;
        d.specialised = false;
        if (!MtlDrawPixel(d, generic, &genericDiscarded, error)) return false;
        ++g_gameStates;
        if (discarded != genericDiscarded || (!discarded && std::memcmp(out, generic, sizeof(out)) != 0)) {
            *error = "specialised and generic differ (fog " + std::to_string(s.fog) + " z " + std::to_string(s.fogZ) + " alpha " +
                     std::to_string(s.alpha) + " projected " + std::to_string(s.proj) + ")";
            return false;
        }
    }
    (void)name;
    return true;
}

static void GameResult(const std::string& name, const std::vector<uint32_t>& tokens) {
    std::string error;
    Sm1Result r;
    bool ok = Translate(tokens, Sm1Options(), &r, &error);
    if (ok) ok = MtlCompile(r.msl, r.stage == Sm1Stage::Pixel, &error);
    if (ok && r.stage == Sm1Stage::Pixel) ok = GamePixelStates(name, r, &error);
    if (ok) {
        ++g_gamePass;
        std::printf("  ok   %s (%s_%d_%d)\n", name.c_str(), r.stage == Sm1Stage::Vertex ? "vs" : "ps", r.major, r.minor);
    } else {
        ++g_gameFail;
        std::printf("  FAIL %s: %s\n", name.c_str(), error.c_str());
    }
    ++g_checks;
    if (!ok) ++g_failures;
}

static void TestGameShaders(const fs::path& root) {
    std::printf("== 3. the game's shaders in %s\n", root.c_str());
    fs::path dx9 = root / "Assets" / "Shaders" / "FX" / "DX9";
    fs::path fxDir = root / "Assets" / "Shaders" / "FX";
    if (!fs::is_directory(dx9)) {
        std::printf("  Assets/Shaders/FX/DX9 not found: skipped\n");
        return;
    }
    if (chdir(root.c_str()) != 0) {
        std::printf("  cannot enter the game folder: skipped\n");
        return;
    }
    // .vsh/.psh. Files that other shaders #include are not shaders of their own.
    std::vector<fs::path> files = FindFiles(dx9, ".vsh", ".psh");
    std::vector<std::string> included;
    for (const fs::path& f : files) {
        FILE* fp = fopen(f.c_str(), "rb");
        if (!fp) continue;
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, fp)) > 0) text.append(buf, n);
        fclose(fp);
        for (size_t at = text.find("#include"); at != std::string::npos; at = text.find("#include", at + 1)) {
            size_t open = text.find('"', at), close = open == std::string::npos ? open : text.find('"', open + 1);
            if (close != std::string::npos) included.push_back(Lower(text.substr(open + 1, close - open - 1)));
        }
    }
    for (const fs::path& f : files) {
        std::string name = f.filename().string();
        if (std::find(included.begin(), included.end(), Lower(name)) != included.end()) {
            ++g_gameSkip;
            std::printf("  --   %s (an include file)\n", name.c_str());
            continue;
        }
        std::string path = WindowsPath(f, root);
        for (char& c : path) c = (char)toupper((unsigned char)c);
        ID3DXBuffer *code = nullptr, *errors = nullptr;
        HRESULT hr = D3DXAssembleShaderFromFileA(path.c_str(), nullptr, nullptr, 0, &code, &errors);
        if (FAILED(hr) || !code) {
            ++g_gameFail, ++g_checks, ++g_failures;
            std::printf("  FAIL %s: assemble: %s\n", name.c_str(), BufferText(errors).c_str());
        } else {
            std::vector<uint32_t> tokens((const uint32_t*)code->GetBufferPointer(),
                                         (const uint32_t*)code->GetBufferPointer() + code->GetBufferSize() / 4);
            GameResult(name, tokens);
        }
        if (code) code->Release();
        if (errors) errors->Release();
    }

    // .fx: the vertex entry point through the HLSL path, and the inline asm shaders
    for (const fs::path& f : FindFiles(fxDir, ".fx", nullptr)) {
        std::string name = f.filename().string();
        std::string path = WindowsPath(f, root);
        ID3DXBuffer *code = nullptr, *errors = nullptr;
        ID3DXConstantTable* table = nullptr;
        HRESULT hr = D3DXCompileShaderFromFileA(path.c_str(), nullptr, nullptr, "VS", "vs_1_1", 0, &code, &errors, &table);
        if (FAILED(hr) || !code) {
            ++g_gameFail, ++g_checks, ++g_failures;
            std::printf("  FAIL %s: VS(): %s\n", name.c_str(), BufferText(errors).c_str());
        } else {
            std::vector<uint32_t> tokens((const uint32_t*)code->GetBufferPointer(),
                                         (const uint32_t*)code->GetBufferPointer() + code->GetBufferSize() / 4);
            GameResult(name + " VS()", tokens);
        }
        if (code) code->Release();
        if (errors) errors->Release();
        if (table) table->Release();

        FILE* fp = fopen(f.c_str(), "rb");
        if (!fp) continue;
        std::string text;
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, fp)) > 0) text.append(buf, n);
        fclose(fp);
        int block = 0;
        for (size_t at = text.find("asm"); at != std::string::npos; at = text.find("asm", at + 1)) {
            size_t brace = text.find_first_not_of(" \t\r\n", at + 3);
            if (brace == std::string::npos || text[brace] != '{') continue;
            int depth = 0;
            size_t end = brace;
            for (; end < text.size(); ++end) {
                if (text[end] == '{') ++depth;
                else if (text[end] == '}' && --depth == 0) break;
            }
            std::string source = text.substr(brace + 1, end - brace - 1);
            std::vector<uint32_t> tokens;
            std::string error;
            std::string label = name + " asm #" + std::to_string(++block);
            if (!Assemble(source, &tokens, &error)) {
                ++g_gameFail, ++g_checks, ++g_failures;
                std::printf("  FAIL %s: %s\n", label.c_str(), error.c_str());
                continue;
            }
            GameResult(label, tokens);
        }
    }
    std::printf("  game shaders: %d translated and compiled, %d failed, %d include files skipped; pixel shaders: %d states drawn specialised and generic\n",
                g_gamePass, g_gameFail, g_gameSkip, g_gameStates);
}

static void Test565() {
    std::printf("== 4. B5G6R5 render target on this GPU\n");
    std::string report, error;
    ++g_checks;
    bool ok = MtlTest565(&report, &error);
    if (!report.empty()) std::printf("  %s\n", report.c_str());
    if (!ok) {
        ++g_failures;
        std::printf("  FAIL: 565: %s\n", error.c_str());
    }
}

int main(int argc, char** argv) {
    TestSnippets("vertex", kVsSnippets, sizeof kVsSnippets / sizeof *kVsSnippets);
    TestSnippets("pixel", kPsSnippets, sizeof kPsSnippets / sizeof *kPsSnippets);
    TestReflection();
    TestPixelShaders();
    TestPixelSpec();
    TestVertexShaders();
    if (argc > 1) TestGameShaders(fs::absolute(argv[1]));
    else std::printf("== 3. the game's shaders: no game folder given, skipped\n");
    Test565();
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
