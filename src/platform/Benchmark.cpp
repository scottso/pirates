#include "platform/Benchmark.h"

#include <stdio.h>

#include <NiD3DShaderFactory.h>
#include <NiDX9Renderer.h>
#include <NiShaderFactory.h>

#include "game/GameGlobals.h"
#include "game/ShipSpawn.h"
#include "render/FShadowManager.h"
#include "render/FrameRender.h"
#include "render/GameCamera.h"
#include "render/Renderer.h"
#include "render/SceneGraph.h"
#include "render/SceneModel.h"
#include "render/ShaderChoice.h"
#include "render/SneakLighting.h"
#include "render/Widescreen.h"
#include "ui/FFont.h"

enum {
    BENCHMARK_MIN_PIXEL_SHADER = 10,  // 1.0, as major * 10 + minor
    BENCHMARK_STUDIES = 4,
    BENCHMARK_COPIES = 16,
    BENCHMARK_LIGHTS = 8,
    BENCHMARK_SLOW_MS = 5000,  // more than this for the timed frames: the slow machine settings
};

static const float BENCHMARK_HALF_PI = 1.5707964f;
static const float BENCHMARK_FOV = 1.0471976f;
#define BENCHMARK_DEG_TO_RAD 0.017453292519943295

// The world camera at (0, y, z), turned by pitch about x from its base rotation.
static __forceinline void AimBenchmarkCamera(float y, float z, float pitch) {
    GameCamera* camera = NiStaticCast(GameCamera, (NiCamera*)g_spCamera);
    camera->SetTranslate(NiPoint3(0.0f, y, z));
    NiMatrix3 turn;
    turn.MakeXRotation(pitch);
    camera->SetRotate(turn * camera->m_baseRotation);
    camera->Animate(0.0f);
}

// Looking down on the studies, with the scene, clip planes and field of view the frames are drawn with.
static __forceinline void ShowBenchmarkStudies() {
    AimBenchmarkCamera(-40.0f, 10000.0f, BENCHMARK_HALF_PI);
    g_spCamera->SetScene(g_spModelRoot);
    SetCameraNearFar(g_spCamera, 1000.0f, 40000.0f);
#ifdef PIRATES_MODERN
    // Widescreen: the screen's own aspect; vanilla passes 16:9 or 4:3 by g_bWidescreen, which nothing sets.
    SetCameraFov(g_spCamera, BENCHMARK_FOV, GetScreenAspect());
#else
    SetCameraFov(g_spCamera, BENCHMARK_FOV, g_bWidescreen ? 16.0f / 9.0f : 4.0f / 3.0f);
#endif
}

// The scene drawn as the town sneak draws it: the depth pass, then the eight lights.
static __forceinline void DrawBenchmarkScene() {
    g_spCamera->Clear(NiRenderer::CLEAR_BACKBUFFER | NiRenderer::CLEAR_STENCIL | NiRenderer::CLEAR_ZBUFFER);
    AttachSneakShader("TownSneakZPass", NiShader::DEFAULT_IMPLEMENTATION, g_spModelRoot);
    g_spCamera->Click();
    AttachSneakShader("TownSneakEightLight", NiShader::DEFAULT_IMPLEMENTATION, g_spModelRoot);
    g_spCamera->Click();
}

static __forceinline void DrawBenchmarkShadowsAndInterface() {
    g_pShadowManager->Render(false);
    if (g_screenId & SCREEN_DRAW_INTERFACE) {
        g_spInterfaceCamera->Clear(NiRenderer::CLEAR_STENCIL | NiRenderer::CLEAR_ZBUFFER);
        g_spInterfaceCamera->Click();
    }
}

// Draws the text once, facing the camera above the studies; the caller detaches and deletes it.
static __forceinline FFontText* ShowBenchmarkText(const char* text) {
    FFontText* label = CreateFontText(g_pDefaultFont, NiPoint3(0.0f, 0.0f, 0.0f), text, FTF_CENTRED,
                                      NiColorA(1.0f, 1.0f, 1.0f, 1.0f));
    g_spModelRoot->AttachChild(label->m_spRoot, true);
    label->m_spRoot->SetRotate(NiMatrix3(NiPoint3::UNIT_X, -NiPoint3::UNIT_Z, NiPoint3::UNIT_Y));
    label->m_spRoot->SetScale(0.25f);
    g_spModelRoot->Update(0.0f, true);
    AimBenchmarkCamera(0.0f, 14000.0f, BENCHMARK_HALF_PI);
    g_spCamera->Clear(NiRenderer::CLEAR_BACKBUFFER | NiRenderer::CLEAR_STENCIL | NiRenderer::CLEAR_ZBUFFER);
    g_spCamera->Click();
    return label;
}

void BenchmarkSystem() {
    unsigned int vertexShaderVersion;
    unsigned int pixelShaderVersion;
    GetSupportedShaderVersions(&vertexShaderVersion, &pixelShaderVersion);
    if (pixelShaderVersion < BENCHMARK_MIN_PIXEL_SHADER) {
        g_bIsSlowMachine = true;
        g_waterDetail = 0;
        g_objectDetail = 0;
        return;
    }

    SceneModel* studies[BENCHMARK_STUDIES];
    studies[0] = new SceneModel("ts_f_gov.nif", 0, g_spModelRoot, 0, 0, 0, 0, 0xffffffff, 0, 0, 0, 0);
    studies[1] = new SceneModel("ts_e_gov.nif", 0, g_spModelRoot, 0, 0, 0, 0, 0xffffffff, 0, 0, 0, 0);
    studies[2] = new SceneModel("ts_s_gov.nif", 0, g_spModelRoot, 0, 0, 0, 0, 0xffffffff, 0, 0, 0, 0);
    studies[3] = new SceneModel("ts_d_gov.nif", 0, g_spModelRoot, 0, 0, 0, 0, 0xffffffff, 0, 0, 0, 0);
    for (unsigned int i = 0; i < BENCHMARK_STUDIES; i++) {
        SceneModel* study = studies[i];
        AttachSneakShader("TownSneakZPass", NiShader::DEFAULT_IMPLEMENTATION, study->GetRoot());
        PrecacheGeometryTree(study->GetRoot(), NiGeometryData::STATIC, -1, -1, NULL, 0, 0);
    }
    g_spRenderer->PerformPrecache();
    SceneModel* copies[BENCHMARK_COPIES];
    for (unsigned int i = 0; i < BENCHMARK_COPIES; i++) {
        copies[i] = studies[i % BENCHMARK_STUDIES]->Clone(false);
    }
    SceneModel* ground = new SceneModel("ground.nif", 0, g_spModelRoot, 0, 0, 0, 0, 0xffffffff, 0, 0, 0, 0);
    ShowBenchmarkStudies();

    // The town sneak's lighting: eight lights in two columns, each turned a further 90 degrees.
    NiD3DShaderFactory* shaders = static_cast<NiD3DShaderFactory*>(NiShaderFactory::GetInstance());
    float intensityMod[4] = {0.0f, 0.9f, 0.0f, 0.0f};
    float redGreenMod[4] = {0.3f, 0.3f, 0.0f, 0.0f};
    float ambient[4] = {0.0f, 0.5f, 0.0f, 0.0f};
    float lightRange = 0.013333334f;
    NiPoint3 lightPositions[BENCHMARK_LIGHTS];
    NiMatrix3 lightRotations[BENCHMARK_LIGHTS];
    float lightHeight = 25.0f;
    unsigned int light = 0;
    for (unsigned int angle = 0; angle < 720; angle += 90) {
        lightPositions[light].x = (float)(light & 1) * 40.0f - 20.0f;
        lightPositions[light].y = (float)light * -20.0f;
        lightPositions[light].z = lightHeight;
        lightRotations[light].MakeZRotation((float)(angle * BENCHMARK_DEG_TO_RAD));
        light++;
    }
    NiPoint3 dirLight(10000000.0f, -5000000.0f, 10000000.0f);
    NiPoint3 backgroundColor(0.0f, 0.0f, 1.0f);
    shaders->UpdateGlobalShaderConstant("fIntensityMod", sizeof(intensityMod), intensityMod);
    shaders->UpdateGlobalShaderConstant("fRedGreenMod", sizeof(redGreenMod), redGreenMod);
    shaders->UpdateGlobalShaderConstant("fAmbient", sizeof(ambient), ambient);
    shaders->UpdateGlobalShaderConstant("f3DirLight", sizeof(dirLight), &dirLight);
    shaders->UpdateGlobalShaderConstant("f3BackgroundColor", sizeof(backgroundColor), &backgroundColor);
    shaders->UpdateGlobalShaderConstant("f3ViewPos", sizeof(NiPoint3),
                                        const_cast<NiPoint3*>(&g_spCamera->GetTranslate()));
    shaders->UpdateGlobalShaderConstant("fLightRange", sizeof(lightRange), &lightRange);
    shaders->UpdateGlobalShaderConstant("f3LightPos1", sizeof(NiPoint3), &lightPositions[0]);
    shaders->UpdateGlobalShaderConstant("f3LightPos2", sizeof(NiPoint3), &lightPositions[1]);
    shaders->UpdateGlobalShaderConstant("f3LightPos3", sizeof(NiPoint3), &lightPositions[2]);
    shaders->UpdateGlobalShaderConstant("f3LightPos4", sizeof(NiPoint3), &lightPositions[3]);
    shaders->UpdateGlobalShaderConstant("f3LightPos5", sizeof(NiPoint3), &lightPositions[4]);
    shaders->UpdateGlobalShaderConstant("f3LightPos6", sizeof(NiPoint3), &lightPositions[5]);
    shaders->UpdateGlobalShaderConstant("f3LightPos7", sizeof(NiPoint3), &lightPositions[6]);
    shaders->UpdateGlobalShaderConstant("f3LightPos8", sizeof(NiPoint3), &lightPositions[7]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot1", sizeof(NiMatrix3), &lightRotations[0]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot2", sizeof(NiMatrix3), &lightRotations[1]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot3", sizeof(NiMatrix3), &lightRotations[2]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot4", sizeof(NiMatrix3), &lightRotations[3]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot5", sizeof(NiMatrix3), &lightRotations[4]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot6", sizeof(NiMatrix3), &lightRotations[5]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot7", sizeof(NiMatrix3), &lightRotations[6]);
    shaders->UpdateGlobalShaderConstant("mtxLightRot8", sizeof(NiMatrix3), &lightRotations[7]);

    FFontText* notice = ShowBenchmarkText("Performing profile...");
    g_spModelRoot->DetachChild(notice->m_spRoot);
    delete notice;

    ground->GetRoot()->SetScale(1.0f);
    g_spModelRoot->AttachChild(ground->GetRoot(), true);
    g_spModelRoot->UpdateProperties();
    g_spModelRoot->UpdateEffects();
    g_spModelRoot->Update(0.0f, true);
    ShowBenchmarkStudies();

    // Timed: a frame for each copy added (16 copies in a 4 x 4 grid at a tenth of their size), then 16 frames of
    // two passes each from a lower, slanting view.
    DWORD start = timeGetTime();
    float copyScale = 0.1f;
    float copyHeight = 1.0f;
    for (unsigned int i = 0; i < BENCHMARK_COPIES; i++) {
        SceneModel* copy = copies[i];
        g_spModelRoot->AttachChild(copy->GetRoot(), true);
        copy->GetRoot()->UpdateProperties();
        copy->GetRoot()->UpdateEffects();
        NiPoint3 position((float)(i % 4) * 35.0f - 55.0f, (float)(i / 4) * -25.0f, copyHeight);
        copy->GetRoot()->SetTranslate(position);
        NiMatrix3 rotation;
        rotation.MakeZRotation((float)(i * 4 * BENCHMARK_DEG_TO_RAD));
        copy->GetRoot()->SetRotate(rotation);
        copy->GetRoot()->SetScale(copyScale);
        copy->GetRoot()->Update(0.0f, true);
        DrawBenchmarkScene();
        NiTArray<SceneModelShadow*>* shadows = copy->m_pShadows;
        if (shadows != NULL) {
            for (unsigned int j = 0; j < shadows->GetEffectiveSize(); j++) {
                g_pShadowManager->m_pShadows->Add(shadows->GetAt(j));
            }
        }
        DrawBenchmarkShadowsAndInterface();
    }
    AimBenchmarkCamera(-4000.0f, 3830.0f, 0.7679449f);
    for (int frame = 0; frame < BENCHMARK_COPIES; frame++) {
        DrawBenchmarkScene();
        DrawBenchmarkScene();
        DrawBenchmarkShadowsAndInterface();
    }
    DWORD elapsed = timeGetTime() - start;

    NiNode* scene = g_spModelRoot;
    for (unsigned int i = 0; i < scene->GetArrayCount(); i++) {
        if (scene->GetAt(i) != NULL) {
            scene->DetachChild(scene->GetAt(i));
        }
    }
    char text[512];
    sprintf(text, "%d", elapsed);
    FFontText* result = ShowBenchmarkText(text);
    g_spModelRoot->DetachChild(result->m_spRoot);
    g_spModelRoot->Update(0.0f, true);
    g_spModelRoot->DetachChild(result->m_spRoot);
    delete result;

    for (unsigned int i = 0; i < BENCHMARK_STUDIES; i++) {
        delete studies[i];
    }
    delete ground;
    for (unsigned int i = 0; i < BENCHMARK_COPIES; i++) {
        delete copies[i];
    }
    g_pShadowManager->m_pShadows->RemoveAll();
#ifndef PIRATES_MODERN
    // (Modern build: no timing verdict. The first run compiles the renderer's pipelines on a cold cache (DXVK, Metal),
    // which inflates the time, and the verdict would be saved to Config.ini for good. The no-pixel-shader return
    // above stays.)
    if (elapsed > BENCHMARK_SLOW_MS) {
        g_bIsSlowMachine = true;
        g_waterDetail = 1;
        g_objectDetail = 0;
    }
#endif
}
