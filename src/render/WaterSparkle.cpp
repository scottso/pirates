#include "render/WaterSparkle.h"

#include <math.h>
#include <windows.h>

#include <NiAlphaProperty.h>
#include <NiD3DShaderFactory.h>
#include <NiMaterialProperty.h>
#include <NiParticleSystem.h>
#include <NiShaderFactory.h>
#include <NiTexturingProperty.h>
#include <NiTriStrips.h>
#include <NiVertexColorProperty.h>
#include <NiZBufferProperty.h>

#ifdef PIRATES_MODERN
#include "core/FrameTime.h"
#endif
#include "core/IniFile.h"
#include "core/MathUtil.h"
#include "core/Remarks.h"
#include "game/GameGlobals.h"
#include "render/ModelParts.h"
#include "render/Renderer.h"
#include "render/SceneGraph.h"
#include "render/Water.h"
#include "terrain/FLandscapeCells.h"
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
#include "platform/SdlHost.h"
#endif

#ifdef PIRATES_MODERN
unsigned int WaterSparkle::MakeSeed(const WaterSparkle* sparkle) {
    static unsigned int s_sparkleSeedCounter;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    unsigned int seed = (unsigned int)now.QuadPart ^ (unsigned int)(now.QuadPart >> 32);
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
    if (!SimClockEnabled())  // a /seed= run's seed is not the heap's
#endif
    seed ^= (unsigned int)(size_t)sparkle;
    seed += ++s_sparkleSeedCounter * 2654435761u;
    return seed;
}
#endif

bool g_bSparkleReflection = true;
bool g_bSparkleTextureAnimation;
int g_sparkleTextureCount = 1;
unsigned int g_sparkleFramesPerTexture;
NiTexturePtr* g_pSparkleTextures;
NiTexturePtr g_spSparkleBaseTexture;
NiTexturePtr g_spSparkleDetailTexture;
float g_sparkleDetailSpeed;
float g_sparkleSpawnDistance;
float g_sparkleTravelDistance;
float g_sparkleSpawnProbability;
float g_sparkleMeanSpeed;
float g_sparkleSpeedVar;
float g_sparkleMeanScale;
float g_sparkleScaleVar;
float g_sparkleTextureScaling;
float g_sparkleBattleScale = 1.0f;
WakeFunction g_sparkleFunctions[SPARKLE_FUNCTION_COUNT] = {{NULL, 1.0f, 0.0f}, {NULL, 1.0f, 0.0f}, {NULL, 1.0f, 0.0f}};
NiNodePtr g_spSwirlModel;
float g_swirlProbability;
float g_swirlDuration;
float g_swirlScale = 1.0f;
float g_swirlUpdateModifier = 1.0f;
float g_swirlTranslate = 1.0f;
float g_swirlMinAlpha;
bool g_bSwirlDisableShipBattle = true;

// A binary angle (a full turn is 2^32) in radians.
#define BINARY_ANGLE_TO_RADIANS (2.0 * 3.14159265358979323846 / 4294967296.0)
// A 32-bit random number as a fraction of 2^32.
#define RANDOM_TO_UNIT (1.0 / 4294967296.0)

#ifdef PIRATES_MODERN
// The frame the sparkles were tuned at: the sailing screen's and the sea battle's (FRAME_MS, 31 ms).
static const double SPARKLE_FRAME_MS = 31.0;
#endif
// World units per flagship position unit.
#define SPARKLE_POSITION_SCALE 1000

// The step of RandomUnit's generator, where the callers inline it.
static inline unsigned int NextSparkleRandom(unsigned int* seed) {
    *seed = *seed * 214013 + 2531011;
    return *seed;
}

static inline float RandomBetween(unsigned int* seed, float low, float high) {
    return (float)(low + (high - low) * NextSparkleRandom(seed) * RANDOM_TO_UNIT);
}

void LoadWaterSparkleSettings(String iniFile) {
    IniFile ini;
    unsigned int vertexShaderVersion;
    unsigned int pixelShaderVersion;
    GetSupportedShaderVersions(&vertexShaderVersion, &pixelShaderVersion);
    if (pixelShaderVersion < 11) {
        return;
    }
    ini.Load(iniFile.m_chars);
    if (!ini.SetGroup("WATERSPARKLE")) {
        OutputMainRemarksF(RL_Always, "[WaterSparkle] Error, could not read ini file: %s", iniFile.m_chars);
        return;
    }
    int value;
    if (ini.GetInt("SparkleReflection", &value)) {
        g_bSparkleReflection = value != 0;
    }
    if (ini.GetInt("SparkleTextureAnimation", &value)) {
        g_bSparkleTextureAnimation = value != 0;
    }
    ini.GetInt("SparkleNumTextures", &value);
    g_sparkleTextureCount = value;
    char textures[1024];
    ini.GetText("SparkleTextures", textures);
    ini.GetInt("SparkleFramesPerTexture", &value);
    g_sparkleFramesPerTexture = value;
    char baseTexture[1024];
    ini.GetText("SparkleBaseTexture", baseTexture);
    char detailTexture[1024];
    ini.GetText("SparkleDetailTexture", detailTexture);
    ini.GetFloat("SparkleDetailSpeed", &g_sparkleDetailSpeed);
    if (g_bSparkleTextureAnimation) {
        g_pSparkleTextures = new NiTexturePtr[g_sparkleTextureCount];
        for (int i = 0; i < g_sparkleTextureCount; i++) {
            String path;
            path.Format(textures, i);
            g_pSparkleTextures[i] = LoadTexture(path.m_chars, 0);
#ifdef PIRATES_BUGFIX
            // The test was of the array, which is never NULL here: a missing texture went unreported.
            if (g_pSparkleTextures[i] == NULL) {
#else
            if (g_pSparkleTextures == NULL) {
#endif
                NiMessageBox(path.m_chars, "Could not find Sparkle Texture!", NULL);
                return;
            }
        }
    } else {
        g_spSparkleBaseTexture = LoadTexture(baseTexture, 0);
        g_spSparkleDetailTexture = LoadTexture(detailTexture, 0);
    }
    ini.GetFloat("SparkleSpawnDistance", &g_sparkleSpawnDistance);
    ini.GetFloat("SparkleTravelDistance", &g_sparkleTravelDistance);
    ini.GetFloat("SparkleSpawnProbability", &g_sparkleSpawnProbability);
    ini.GetFloat("SparkleMeanSpeed", &g_sparkleMeanSpeed);
    ini.GetFloat("SparkleSpeedVar", &g_sparkleSpeedVar);
    ini.GetFloat("SparkleMeanScale", &g_sparkleMeanScale);
    ini.GetFloat("SparkleScaleVar", &g_sparkleScaleVar);
    ini.GetFloat("SparkleTextureScaling", &g_sparkleTextureScaling);
    ini.GetFloat("SparkleBattleScale", &g_sparkleBattleScale);

    char path[1024];
    float scale;
    float offset;
    ini.GetText("SparkleAlphaFunction", path);
    ini.GetFloat("SparkleAlphaScale", &scale);
    ini.GetFloat("SparkleAlphaOffset", &offset);
    g_sparkleFunctions[SPF_Alpha].Load(path, scale, offset);
    ini.GetText("SparkleRotationFunction", path);
    ini.GetFloat("SparkleRotationScale", &scale);
    ini.GetFloat("SparkleRotationOffset", &offset);
    g_sparkleFunctions[SPF_Rotation].Load(path, scale, offset);
    ini.GetText("SparkleScaleFunction", path);
    ini.GetFloat("SparkleScaleScale", &scale);
    ini.GetFloat("SparkleScaleOffset", &offset);
    g_sparkleFunctions[SPF_Scale].Load(path, scale, offset);

    ini.GetText("SwirlModel", path);
    ini.GetFloat("SwirlProbability", &g_swirlProbability);
    ini.GetFloat("SwirlDuration", &g_swirlDuration);
    ini.GetFloat("SwirlScale", &g_swirlScale);
    ini.GetFloat("SwirlUpdateModifier", &g_swirlUpdateModifier);
    ini.GetFloat("SwirlTranslate", &g_swirlTranslate);
    ini.GetFloat("SwirlMinAlpha", &g_swirlMinAlpha);
    if (ini.GetInt("SwirlDisableShipBattle", &value)) {
        g_bSwirlDisableShipBattle = value != 0;
    }
    g_spSwirlModel = LoadNif(path);
    if (g_spSwirlModel == NULL) {
        NiMessageBox(path, "Error loading swirl model", NULL);
    }

    // The swirl's particles stay where they are emitted, one level up from their emitter's node.
    ParticleSystemFunctor setUp;
    MoveUpFunctor moveUp(&NiParticleSystem::m_RTTI, 1, true, true);
    SceneFunctorList functors;
    setUp.m_bSetWorldSpace = true;
    setUp.m_bWorldSpace = false;
    functors.Add(&setUp);
    functors.Add(&moveUp);
    TraverseScene(g_spSwirlModel, &functors, 0, 0);
}

void ShutdownWaterSparkles() {
    if (g_pSparkleTextures != NULL) {
        for (unsigned int i = 0; i < (unsigned int)g_sparkleTextureCount; i++) {
            g_pSparkleTextures[i] = NULL;
        }
        delete[] g_pSparkleTextures;
        g_pSparkleTextures = NULL;
    }
    for (int i = 0; i < SPARKLE_FUNCTION_COUNT; i++) {
        g_sparkleFunctions[i].m_spImage = NULL;
    }
    g_spSparkleBaseTexture = NULL;
    g_spSparkleDetailTexture = NULL;
    g_spSwirlModel = NULL;
}

WaterSparkle::~WaterSparkle() {
    if (m_spSparkle != NULL) {
        if (m_spSparkle->GetParent() != NULL) {
            m_spSparkle->GetParent()->DetachChild(m_spSparkle);
        }
        m_spSparkle = NULL;
    }
    if (m_spSwirl != NULL) {
        if (m_spSwirl->GetParent() != NULL) {
            m_spSwirl->GetParent()->DetachChild(m_spSwirl);
        }
        m_spSwirl = NULL;
    }
}

void WaterSparkle::SetActive(bool active) {
    if (m_bActive == active) {
        return;
    }
    CreateGeometry();
    m_spSparkle->SetAppCulled(false);
    m_bActive = active;
    if (!active) {
        if (m_spSparkle != NULL) {
            m_spSparkle->SetAppCulled(true);
            m_spSwirl->SetAppCulled(true);
        }
        return;
    }

    // Away from the wind.
    float heading = (float)(g_windFromHeading * BINARY_ANGLE_TO_RADIANS);
    m_direction.x = -(float)sin((double)heading);
    m_direction.y = -(float)cos((double)heading);
    m_direction.Unitize();

    m_scale = RandomBetween(&m_seed, g_sparkleMeanScale - g_sparkleScaleVar, g_sparkleScaleVar + g_sparkleMeanScale);
    m_spSparkle->SetScale((float)fabs((double)m_scale));
    SetTextureScale(g_sparkleTextureScaling);
    m_distance = 0.0f;

    // Somewhere within SparkleSpawnDistance of the flagship.
    float distance = (float)(g_sparkleSpawnDistance * NextSparkleRandom(&m_seed) * RANDOM_TO_UNIT);
    double angle = NextSparkleRandom(&m_seed) * BINARY_ANGLE_TO_RADIANS;
    int x = g_ships[0].xPosHi / SPARKLE_POSITION_SCALE - (int)(cos(angle) * distance);
    int y = g_ships[0].yPosHi / SPARKLE_POSITION_SCALE - (int)(sin(angle) * distance);
    NiPoint3 position((float)x, (float)y, 0.0f);
    NiMatrix3 rotation;
    rotation.MakeZRotation(heading);
    m_spSparkle->SetTranslate(position);
    m_spSparkle->SetRotate(rotation);

    m_speed = RandomBetween(&m_seed, g_sparkleMeanSpeed - g_sparkleSpeedVar, g_sparkleSpeedVar + g_sparkleMeanSpeed);
    m_texture = 0;
    m_textureFrames = 0;
#ifdef PIRATES_MODERN
    m_textureTicks = 0.0;
#endif
    NiTexturingProperty* texturing =
        static_cast<NiTexturingProperty*>(m_spSparkle->GetAt(0)->GetProperty(NiProperty::TEXTURING));
    if (g_bSparkleTextureAnimation) {
        texturing->SetBaseTexture(g_pSparkleTextures[0]);
    }
    if (g_bSparkleReflection) {
        NiNode* sparkle = m_spSparkle;
        g_pWater->AddReflectedObject(sparkle);
    }
}

void WaterSparkle::SetAlpha(float alpha) {
    if (m_spSparkle == NULL || m_spSparkle->GetAt(0) == NULL) {
        return;
    }
    NiGeometryData* data = static_cast<NiGeometry*>(m_spSparkle->GetAt(0))->GetModelData();
    NiColorA* colors = data->GetColors();
    for (unsigned int i = 0; i < data->GetVertexCount(); i++) {
        colors[i].a = alpha;
    }
    data->MarkAsChanged(NiGeometryData::COLOR_MASK);
}

void WaterSparkle::SetColor(NiColor color) {
    if (m_spSparkle != NULL && m_spSparkle->GetAt(0) != NULL) {
        NiGeometryData* data = static_cast<NiGeometry*>(m_spSparkle->GetAt(0))->GetModelData();
        NiColorA* colors = data->GetColors();
        for (unsigned int i = 0; i < data->GetVertexCount(); i++) {
            colors[i].r = min(max(color.r, 0.0f), 1.0f);
            colors[i].g = min(max(color.g, 0.0f), 1.0f);
            colors[i].b = min(max(color.b, 0.0f), 1.0f);
        }
        data->MarkAsChanged(NiGeometryData::COLOR_MASK);
    }
    if (m_spSwirl != NULL) {
        SetEmittanceRecursive(m_spSwirl, &color);
    }
}

void WaterSparkle::SetRotationDegrees(float degrees) {
    NiMatrix3 rotation;
    rotation.MakeZRotation((float)(degrees * (3.14159265358979323846 / 180.0)));
    if (m_spSparkle != NULL && m_spSparkle->GetAt(0) != NULL) {
        m_spSparkle->GetAt(0)->SetRotate(rotation);
    }
}

void WaterSparkle::SetTexture(unsigned int frame) {
    if (!g_bSparkleTextureAnimation) {
        return;
    }
    unsigned int texture = frame % g_sparkleTextureCount;
    if (m_spSparkle != NULL && m_spSparkle->GetAt(0) != NULL && texture != m_texture) {
        NiTexturingProperty* texturing =
            static_cast<NiTexturingProperty*>(m_spSparkle->GetAt(0)->GetProperty(NiProperty::TEXTURING));
        m_texture = texture;
        m_textureFrames = 0;
#ifdef PIRATES_MODERN
        m_textureTicks = 0.0;
#endif
        texturing->SetBaseTexture(g_pSparkleTextures[texture]);
    }
}

void WaterSparkle::SetTextureScale(float scale) {
    if (m_spSparkle == NULL || m_spSparkle->GetAt(0) == NULL) {
        return;
    }
    NiGeometryData* data = static_cast<NiGeometry*>(m_spSparkle->GetAt(0))->GetModelData();
    NiPoint2* texture = data->GetTextureSet(0);
    for (int i = 0; i < SPARKLE_VERTEX_COUNT; i++) {
        texture[i] = NiPoint2((unsigned int)i % 2 == 0 ? 0.0f : scale, (unsigned int)i / 2 == 0 ? 0.0f : scale);
    }
    data->SetConsistency(NiGeometryData::MUTABLE);
    data->MarkAsChanged(NiGeometryData::TEXTURE_MASK);
}

void WaterSparkle::Update(float time) {
    bool moving = true;
    unsigned int vertexShaderVersion;
    unsigned int pixelShaderVersion;
    GetSupportedShaderVersions(&vertexShaderVersion, &pixelShaderVersion);
    if (pixelShaderVersion < 11) {
        return;
    }
#ifdef PIRATES_MODERN
    // The original rolled the spawn, stepped the texture and rolled the swirl once a frame of the sea's ~31 ms; over
    // this frame's share of one, so that as many sparkles and swirls come a second at any frame rate.
    double ticks = FrameTicks(SPARKLE_FRAME_MS);
#endif
    if (!m_bActive) {
#ifdef PIRATES_MODERN
        if (NextSparkleRandom(&m_seed) * RANDOM_TO_UNIT <= 1.0 - EaseOverFrame(g_sparkleSpawnProbability, ticks)) {
#else
        if (NextSparkleRandom(&m_seed) * RANDOM_TO_UNIT <= 1.0f - g_sparkleSpawnProbability) {
#endif
            moving = false;
        } else {
            SetActive(true);
            m_lastTime = time;
        }
    }

    if (m_spSwirl != NULL && m_spSwirl->GetParent() != NULL) {
        float travelled = (time - m_lastTime) * m_speed;
        NiPoint3 direction(m_direction.x, m_direction.y, 0.0f);
        m_spSwirl->SetTranslate(m_spSwirl->GetTranslate() + direction * travelled * g_swirlTranslate);
        m_spSwirl->Update((time - m_swirlStartTime) * g_swirlUpdateModifier, true);
        if ((time - m_swirlStartTime) * g_swirlUpdateModifier > g_swirlDuration) {
            g_spWaterRoot->DetachChild(m_spSwirl);
        }
    }

    if (!moving) {
        return;
    }
    if (m_distance > g_sparkleTravelDistance) {
        SetActive(false);
        return;
    }

    float travelled = (time - m_lastTime) * m_speed;
    m_distance += travelled;
    NiPoint3 position = m_spSparkle->GetTranslate();
    position.x += m_direction.x * travelled;
    position.y += m_direction.y * travelled;
    position.z = 0.0f;
    m_spSparkle->SetTranslate(position);

    float along = m_distance / g_sparkleTravelDistance;
    if (along < 0.0f) {
        along = 0.0f;
    } else if (along > 1.0f) {
        along = 1.0f;
    }
    float alpha = g_sparkleFunctions[SPF_Alpha].Sample(along);
    SetAlpha(alpha);
    SetRotationDegrees(g_sparkleFunctions[SPF_Rotation].Sample(along));
    float scale = g_sparkleFunctions[SPF_Scale].SampleNearest(along);
    m_spSparkle->SetScale((float)fabs((double)(m_battleScale * m_scale * scale)));
    m_lastTime = time;
#ifdef PIRATES_MODERN
    m_textureTicks += ticks;
    if (m_textureTicks >= g_sparkleFramesPerTexture) {
        SetTexture(m_texture + 1);
    }
#else
    if (++m_textureFrames >= g_sparkleFramesPerTexture) {
        SetTexture(m_texture + 1);
    }
#endif
    m_spSparkle->Update(time, true);

    // Sometimes a swirl where a bright enough sparkle is.
    if (m_spSwirl->GetParent() != NULL) {
        return;
    }
#ifdef PIRATES_MODERN
    if (RandomUnit(&m_seed) > 1.0 - EaseOverFrame(g_swirlProbability, ticks) && alpha >= g_swirlMinAlpha &&
#else
    if (RandomUnit(&m_seed) > 1.0f - g_swirlProbability && alpha >= g_swirlMinAlpha &&
#endif
        (!m_bShipBattle || !g_bSwirlDisableShipBattle)) {
        g_spWaterRoot->AttachChild(m_spSwirl, true);
        m_spSwirl->SetTranslate(position);
        NiMatrix3 rotation;
        rotation.MakeZRotation((float)(g_windFromHeading * BINARY_ANGLE_TO_RADIANS));
        m_spSparkle->SetRotate(rotation);
        m_spSwirl->SetRotate(rotation);
        m_swirlStartTime = time;
        m_spSwirl->SetScale((float)fabs((double)g_swirlScale));
        m_spSwirl->Update(0.0f, true);
    }
}

void WaterSparkle::CreateGeometry() {
    if (m_spSparkle != NULL) {
        return;
    }
    NiPoint3* vertices = new NiPoint3[SPARKLE_VERTEX_COUNT];
    NiPoint3* normals = new NiPoint3[SPARKLE_VERTEX_COUNT];
    NiColorA* colors = new NiColorA[SPARKLE_VERTEX_COUNT];
    // A second set for the detail texture, without the animation.
    NiPoint2* texture = new NiPoint2[SPARKLE_VERTEX_COUNT * (g_bSparkleTextureAnimation ? 1 : 2)];
    unsigned short* strip = new unsigned short[SPARKLE_VERTEX_COUNT];
    unsigned short* stripLengths = new unsigned short[1];

    NiMaterialPropertyPtr spMaterial = new NiMaterialProperty;
    NiVertexColorPropertyPtr spVertexColor = new NiVertexColorProperty;
    NiAlphaPropertyPtr spAlpha = new NiAlphaProperty;
    NiZBufferPropertyPtr spZBuffer = new NiZBufferProperty;
    spMaterial->SetAlpha(1.0f);
    spMaterial->SetAmbientColor(NiColor::WHITE);
    spMaterial->SetDiffuseColor(NiColor::WHITE);
    spVertexColor->SetSourceMode(NiVertexColorProperty::SOURCE_IGNORE);
    spVertexColor->SetLightingMode(NiVertexColorProperty::LIGHTING_E_A_D);
    spAlpha->SetAlphaBlending(true);
    spAlpha->SetSrcBlendMode(NiAlphaProperty::ALPHA_SRCALPHA);
    spAlpha->SetDestBlendMode(NiAlphaProperty::ALPHA_INVSRCALPHA);
    spAlpha->SetAlphaTesting(false);
    spAlpha->SetNoSorter(true);
    spZBuffer->SetZBufferTest(true);
    spZBuffer->SetZBufferWrite(true);

    // A unit square in the plane, as a strip: (-1, -1), (1, -1), (-1, 1), (1, 1).
    NiPoint3 normal(0.0f, 0.0f, 1.0f);
    for (int i = 0; i < SPARKLE_VERTEX_COUNT; i++) {
        vertices[i] = NiPoint3(i % 2 == 0 ? -1.0f : 1.0f, i / 2 == 0 ? -1.0f : 1.0f, 0.0f);
        normals[i] = normal;
        colors[i] = NiColorA::WHITE;
        texture[i] = NiPoint2(i % 2 == 0 ? 0.0f : 1.0f, i / 2 == 0 ? 0.0f : 1.0f);
        if (!g_bSparkleTextureAnimation) {
            texture[i + SPARKLE_VERTEX_COUNT] = NiPoint2(i % 2 == 0 ? 0.0f : 1.0f, i / 2 == 0 ? 0.0f : 1.0f);
        }
        strip[i] = (unsigned short)i;
    }
    stripLengths[0] = SPARKLE_VERTEX_COUNT;

    m_spSparkle = new NiNode(1);
    NiTriStripsPtr spGeometry = new NiTriStrips(SPARKLE_VERTEX_COUNT, vertices, normals, colors, texture,
        g_bSparkleTextureAnimation ? 1 : 2, NiGeometryData::NBT_METHOD_NONE, SPARKLE_VERTEX_COUNT - 2, 1,
        stripLengths, strip);
    spGeometry->AttachProperty(spVertexColor);
    spGeometry->AttachProperty(spAlpha);
    spGeometry->AttachProperty(spMaterial);
    spGeometry->AttachProperty(spZBuffer);
    if (!g_bSparkleTextureAnimation) {
        NiTexturingProperty* texturing = new NiTexturingProperty;
        NiTexturingProperty::Map* detail = new NiTexturingProperty::Map(g_spSparkleDetailTexture, 0,
            NiTexturingProperty::CLAMP_S_CLAMP_T, NiTexturingProperty::FILTER_BILERP);
        texturing->SetBaseTexture(g_spSparkleBaseTexture);
        texturing->SetDetailMap(detail);
        spGeometry->AttachProperty(texturing);
        NiShaderFactory::AttachShader(spGeometry, "TWaterSparkle_11", 0);
    } else {
        spGeometry->AttachProperty(new NiTexturingProperty);
    }
    spGeometry->SetRotate(NiMatrix3::IDENTITY);
    m_spSparkle->AttachChild(spGeometry, true);
    g_spWaterRoot->AttachChild(m_spSparkle, true);
    m_spSparkle->UpdateProperties();
    m_spSparkle->UpdateEffects();
    NiD3DShaderFactory::UpdateGlobalShaderConstant("fSparkleAnimSpeed", sizeof(g_sparkleDetailSpeed),
        &g_sparkleDetailSpeed);

    m_spSwirl = static_cast<NiNode*>(g_spSwirlModel->Clone());
    g_spWaterRoot->AttachChild(m_spSwirl, true);
    m_spSwirl->UpdateEffects();
    m_spSwirl->UpdateProperties();
    g_spWaterRoot->DetachChild(m_spSwirl);
}

void SetEmittance(NiAVObject* object, const NiColor* const& color) {
    NiMaterialProperty* material = static_cast<NiMaterialProperty*>(object->GetProperty(NiProperty::MATERIAL));
    NiVertexColorProperty* vertexColor =
        static_cast<NiVertexColorProperty*>(object->GetProperty(NiProperty::VERTEX_COLOR));
    if (vertexColor == NULL || material == NULL) {
        if (!NiIsKindOf(NiGeometry, object)) {
            return;
        }
        if (material == NULL) {
            material = new NiMaterialProperty;
            object->AttachProperty(material);
        }
        if (vertexColor == NULL) {
            vertexColor = new NiVertexColorProperty;
            object->AttachProperty(vertexColor);
        }
    }
    material->SetEmittance(*color);
    material->SetDiffuseColor(g_tavernBackgroundColor);
    material->SetAmbientColor(NiColor::WHITE);
    vertexColor->SetLightingMode(NiVertexColorProperty::LIGHTING_E);
    vertexColor->SetSourceMode(NiVertexColorProperty::SOURCE_IGNORE);
}
