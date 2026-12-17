#include "render/SceneLighting.h"

#include <NiD3DShaderFactory.h>
#include <NiFogProperty.h>
#include <NiTexturingProperty.h>
#include <dxdiag.h>
#include <math.h>
#include <string.h>

#include "core/IniFile.h"
#include "game/CityEconomy.h"
#include "game/GameGlobals.h"
#include "game/ShipSpawn.h"
#include "input/Input.h"
#include "render/FShadowManager.h"
#include "render/FrameRender.h"
#include "render/GameCamera.h"
#include "render/HudDraw.h"
#include "render/InterfaceTexture.h"
#include "render/Renderer.h"
#include "render/Water.h"
#include "render/Widescreen.h"

NiCameraPtr g_cameraStack[10];
int g_cameraDepth;

int g_placedCameraX = -1;
int g_placedCameraY;
int g_placedCameraZ;
int g_placedCameraAngleY = -1;
int g_placedCameraAngleZ;
int g_placedCameraAngleX;
int g_placedCameraFov;

// ---- DirectX version

HRESULT GetDXVersionViaDxDiag(DWORD* major, DWORD* minor, char* letter) {
    bool gotMajor = false;
    bool gotMinor = false;
    bool gotLetter = false;
    bool gotVersion = false;
    // COM may already be initialised with another concurrency model; then it must not be uninitialised here.
    bool cleanupCom = SUCCEEDED(CoInitialize(NULL));
    IDxDiagProvider* provider = NULL;
    if (SUCCEEDED(CoCreateInstance(CLSID_DxDiagProvider, NULL, CLSCTX_INPROC_SERVER, IID_IDxDiagProvider,
                                   (void**)&provider))) {
        DXDIAG_INIT_PARAMS params;
        ZeroMemory(&params, sizeof(params));
        params.dwSize = sizeof(params);
        params.dwDxDiagHeaderVersion = DXDIAG_DX9_SDK_VERSION;
        params.bAllowWHQLChecks = FALSE;
        params.pReserved = NULL;
        if (SUCCEEDED(provider->Initialize(&params))) {
            IDxDiagContainer* root = NULL;
            IDxDiagContainer* systemInfo = NULL;
            if (SUCCEEDED(provider->GetRootContainer(&root))) {
                if (SUCCEEDED(root->GetChildContainer(L"DxDiag_SystemInfo", &systemInfo))) {
                    VARIANT value;
                    VariantInit(&value);
                    if (SUCCEEDED(systemInfo->GetProp(L"dwDirectXVersionMajor", &value)) && value.vt == VT_UI4) {
                        if (major != NULL) {
                            *major = value.ulVal;
                        }
                        gotMajor = true;
                    }
                    VariantClear(&value);
                    if (SUCCEEDED(systemInfo->GetProp(L"dwDirectXVersionMinor", &value)) && value.vt == VT_UI4) {
                        if (minor != NULL) {
                            *minor = value.ulVal;
                        }
                        gotMinor = true;
                    }
                    VariantClear(&value);
                    if (SUCCEEDED(systemInfo->GetProp(L"szDirectXVersionLetter", &value)) && value.vt == VT_BSTR
                        && SysStringLen(value.bstrVal) != 0) {
                        char text[10];
                        WideCharToMultiByte(CP_ACP, 0, value.bstrVal, -1, text, sizeof(text), NULL, NULL);
                        if (letter != NULL) {
                            *letter = text[0];
                        }
                        gotLetter = true;
                    }
                    VariantClear(&value);
                    if (gotMajor && gotMinor && gotLetter) {
                        gotVersion = true;
                    }
                    systemInfo->Release();
                }
                root->Release();
            }
        }
        provider->Release();
    }
    if (cleanupCom) {
        CoUninitialize();
    }
    return gotVersion ? S_OK : E_FAIL;
}

void GetDirectXVersion(DWORD* version) {
    if (version != NULL) {
        *version = 0;
    }
    DWORD major = 0;
    DWORD minor = 0;
    char letter = ' ';
    GetDXVersionViaDxDiag(&major, &minor, &letter);
    if (version != NULL) {
        DWORD combined = major;
        combined <<= 8;
        combined += minor;
        combined <<= 8;
        if (letter >= 'a' && letter <= 'z') {
            combined += letter - 'a' + 1;
        }
        *version = combined;
    }
}

// ---- The world camera

void PlaceCamera(int x, int y, int z, int angleY, int angleZ, int angleX, int fov) {
    // The camera looks along its local x; this turns it to look along +y with +z up before the angles apply.
    static NiMatrix3 s_basis(NiPoint3::UNIT_Y, NiPoint3::UNIT_Z, NiPoint3::UNIT_X);
    if (g_bFreeCamera) {
        NiMatrix3 rotationY;
        rotationY.MakeYRotation(HeadingToRadians(g_freeCameraAngles[0]));
        NiMatrix3 rotationZ;
        rotationZ.MakeZRotation(HeadingToRadians(g_freeCameraAngles[1]));
        NiMatrix3 rotationX;
        rotationX.MakeXRotation(HeadingToRadians(g_freeCameraAngles[2]));
        g_spCamera->SetRotate(s_basis * rotationY * rotationZ * rotationX);
        g_spCamera->SetTranslate(g_freeCameraPosition);
        AnimateCamera(g_spCamera, 0.0f);
        return;
    }
    if (angleY != g_placedCameraAngleY || angleZ != g_placedCameraAngleZ || angleX != g_placedCameraAngleX) {
        NiMatrix3 rotationY;
        rotationY.MakeYRotation(HeadingToRadians(angleY));
        NiMatrix3 rotationZ;
        rotationZ.MakeZRotation(HeadingToRadians(angleZ));
        NiMatrix3 rotationX;
        rotationX.MakeXRotation(HeadingToRadians(angleX));
        g_spCamera->SetRotate(s_basis * rotationY * rotationZ * rotationX);
        AnimateCamera(g_spCamera, 0.0f);
        g_placedCameraAngleY = angleY;
        g_placedCameraAngleZ = angleZ;
        g_placedCameraAngleX = angleX;
    }
    if (fov != g_placedCameraFov) {
#ifdef PIRATES_MODERN
        // Widescreen: the screen's own aspect; vanilla passes 16:9 or 4:3 by g_bWidescreen, which nothing sets.
        SetCameraFov(g_spCamera, HeadingToDegrees(fov), GetScreenAspect());
#else
        SetCameraFov(g_spCamera, HeadingToDegrees(fov), g_bWidescreen ? WIDESCREEN_ASPECT : STANDARD_ASPECT);
#endif
        g_placedCameraFov = fov;
    }
    if (x != g_placedCameraX || y != g_placedCameraY || z != g_placedCameraZ) {
        g_spCamera->SetTranslate(NiPoint3((float)x, (float)y, (float)z));
        g_placedCameraX = x;
        g_placedCameraY = y;
        g_placedCameraZ = z;
    }
}

#ifdef PIRATES_MODERN
void PlaceCameraF(float x, float y, float z, int angleY, int angleZ, int angleX, int fov) {
    PlaceCamera((int)x, (int)y, (int)z, angleY, angleZ, angleX, fov);
    if (g_bFreeCamera) {
        return;
    }
    g_spCamera->SetTranslate(NiPoint3(x, y, z));
    // Not a whole-unit place: the next PlaceCamera sets its own.
    g_placedCameraX = -1000000;
}
#endif

void PlaceCameraTenths(int x, int y, int z, int angleY, int angleZ, int angleX, int fov) {
    static NiMatrix3 s_basis(NiPoint3::UNIT_Y, NiPoint3::UNIT_Z, NiPoint3::UNIT_X);
    if (g_bFreeCamera) {
        NiMatrix3 rotationY;
        rotationY.MakeYRotation(HeadingToRadians(g_freeCameraAngles[0]));
        NiMatrix3 rotationZ;
        rotationZ.MakeZRotation(HeadingToRadians(g_freeCameraAngles[1]));
        NiMatrix3 rotationX;
        rotationX.MakeXRotation(HeadingToRadians(g_freeCameraAngles[2]));
        g_spCamera->SetRotate(s_basis * rotationY * rotationZ * rotationX);
        g_spCamera->SetTranslate(g_freeCameraPosition);
        AnimateCamera(g_spCamera, 0.0f);
        return;
    }
    if (angleY != g_placedCameraAngleY || angleZ != g_placedCameraAngleZ || angleX != g_placedCameraAngleX) {
        NiMatrix3 rotationY;
        rotationY.MakeYRotation(HeadingToRadians(angleY));
        NiMatrix3 rotationZ;
        rotationZ.MakeZRotation(HeadingToRadians(angleZ));
        NiMatrix3 rotationX;
        rotationX.MakeXRotation(HeadingToRadians(angleX));
        g_spCamera->SetRotate(s_basis * rotationY * rotationZ * rotationX);
        AnimateCamera(g_spCamera, 0.0f);
        g_placedCameraAngleY = angleY;
        g_placedCameraAngleZ = angleZ;
        g_placedCameraAngleX = angleX;
    }
    if (fov != g_placedCameraFov) {
#ifdef PIRATES_MODERN
        // Widescreen: as PlaceCamera.
        SetCameraFov(g_spCamera, HeadingToDegrees(fov), GetScreenAspect());
#else
        SetCameraFov(g_spCamera, HeadingToDegrees(fov), g_bWidescreen ? WIDESCREEN_ASPECT : STANDARD_ASPECT);
#endif
        g_placedCameraFov = fov;
    }
    if (x != g_placedCameraX || y != g_placedCameraY || z != g_placedCameraZ) {
        g_spCamera->SetTranslate(NiPoint3(x * 0.1f, y * 0.1f, z * 0.1f));
        g_placedCameraX = x;
        g_placedCameraY = y;
        g_placedCameraZ = z;
    }
}

#ifdef PIRATES_MODERN
void PoseSceneCameraAt(SceneModel* camera, int animation, double timeMs, int x, int y, int z, int angleX, int angleY,
                       int angleZ) {
#else
void PoseSceneCameraAt(SceneModel* camera, int animation, int timeMs, int x, int y, int z, int angleX, int angleY,
                       int angleZ) {
#endif
    DrawModelAt(camera, x, y, z, angleX, angleY, angleZ, -1, 0, 100);
    camera->SetAnimationTime(animation, timeMs);
    camera->Animate();
    camera->m_bDrawn = false;
}

// The next PlaceCamera sets every part of the camera.
static void ResetCameraPlacement() {
    g_placedCameraAngleY = -50000;
    g_placedCameraAngleZ = -50000;
    g_placedCameraAngleX = -50000;
    g_placedCameraFov = 10000;
    g_placedCameraX = -1000000;
    g_placedCameraY = -1000000;
    g_placedCameraZ = -1000000;
}

void InheritClipPlanes(NiCamera* from, NiCamera* to) {
    NiFrustum frustum = from->GetViewFrustum();
    SetCameraNearFar(to, frustum.m_fNear, frustum.m_fFar);
    g_pShadowManager->m_spCamera = to;
    g_pShadowManager->m_bCameraChanged = true;
}

void PushCamera(NiCameraPtr camera) {
    g_cameraStack[g_cameraDepth++] = g_spCamera;
    InheritClipPlanes(g_spCamera, camera);
    g_spCamera = camera;
    g_spCamera->SetRenderer(g_spRenderer);
    g_spCamera->SetScene(g_spSceneRoot);
#ifdef PIRATES_MODERN
    // Widescreen: every pushed camera (a scene model's own, the pedia's picture camera) gets the screen's aspect,
    // keeping its 4:3 frustum's height; on a 4:3 screen it stays as authored, as in vanilla. Vanilla refits it to 16:9
    // with the same diagonal when g_bWidescreen is set, which nothing does.
    if (!IsStandardAspectScreen()) {
        SetCameraFov(camera, GetCameraFov(camera), GetScreenAspect());
    }
    SetSceneAspectCap(g_cameraDepth, 0.0f);
#else
    if (g_bWidescreen) {
        SetCameraFov(camera, GetCameraFov(camera), WIDESCREEN_ASPECT);
    }
#endif
    ResetCameraPlacement();
}

void PopCamera() {
    g_cameraDepth--;
    NiCameraPtr camera = g_cameraStack[g_cameraDepth];
    g_cameraStack[g_cameraDepth] = NULL;
    InheritClipPlanes(g_spCamera, camera);
    g_spCamera = camera;
    ResetCameraPlacement();
}

void PushModelCamera(SceneModel* model, const char* cameraName) {
    NiAVObject* object = model->GetRoot()->GetObjectByName(cameraName);
    while (object != NULL) {
        if (NiIsKindOf(NiNode, object)) {
            object = ((NiNode*)object)->GetAt(0);
            continue;
        }
        NiCamera* camera = NiIsKindOf(NiCamera, object) ? (NiCamera*)object : NULL;
        if (camera != NULL) {
            PushCamera(camera);
#ifdef PIRATES_MODERN
            // Widescreen: a model's own camera shows an authored set built for 4:3; past the cap the screen is black
            // so its unbuilt edges do not show. Vanilla shows the set at 4:3 only.
            SetSceneAspectCap(g_cameraDepth, SET_SCENE_ASPECT_CAP);
#endif
        }
        return;
    }
}

bool FindCameraTransform(NiAVObject* object, NiPoint3* position, NiMatrix3* rotation) {
    if (object == NULL) {
        return false;
    }
    if (object->GetRTTI() == &NiCamera::m_RTTI && !object->GetAppCulled()) {
        *position = object->GetWorldTranslate();
        *rotation = object->GetWorldRotate();
        return true;
    }
    if (NiIsKindOf(NiNode, object)) {
        NiNode* node = (NiNode*)object;
        for (unsigned int i = 0; i < node->GetArrayCount(); i++) {
            NiAVObject* child = node->GetAt(i);
            if (child != NULL && FindCameraTransform(child, position, rotation)) {
                return true;
            }
        }
    }
    return false;
}

// ---- Fog, sky and the time of day

void SetFogColor(NiColor colour) {
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    fog->SetFogColor(colour);
    UpdateFogShaderConstants();
}

NiColor GetFogColor() {
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    return fog->GetFogColor();
}

void SetFogDepthPercent(int percent) {
    float depth = (100 - percent) * 0.01f;
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    fog->SetDepth(depth < 0.0f ? 0.0f : depth);
    UpdateFogShaderConstants();
}

int GetFogDepthPercent() {
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    return 100 - (int)((fog->GetDepth() + 0.005f) * 100.0f);
}

void UpdateFogShaderConstants() {
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    float values[4];
    NiColorA colour;
    if (fog == NULL) {
        values[3] = 0.5f;
        values[2] = 0.5f;
        values[1] = 0.5f;
        values[0] = 0.5f;
    } else {
        NiColor fogColour = fog->GetFogColor();
        colour = NiColorA(fogColour.r, fogColour.g, fogColour.b, 1.0f);
        values[0] = 1.0f / g_spCamera->GetViewFrustum().m_fFar;
        values[1] = 1.0f - fog->GetDepth();
        values[2] = 1.0f / (1.0f - values[1]);
    }
    NiD3DShaderFactory::UpdateGlobalShaderConstant("f4FogColor", sizeof(colour), &colour);
    NiD3DShaderFactory::UpdateGlobalShaderConstant("f3FogValues", 3 * sizeof(float), values);
}

void PaintSkyGradient(NiSourceTexture* texture, const NiColor* top, const NiColor* bottom) {
    texture->SetStatic(false);
    NiPixelData* pixelData = texture->GetSourcePixelData();
    if (pixelData == NULL) {
        texture->LoadPixelDataFromFile();
        pixelData = texture->GetSourcePixelData();
    }
    NiPixelFormat format = pixelData->GetPixelFormat();
    if (format.GetFormat() != NiPixelFormat::RGB) {
        return;
    }
    unsigned int* pixel = (unsigned int*)pixelData->GetPixels();
    if (pixel != NULL) {
        int width = pixelData->GetWidth();
        int height = pixelData->GetHeight();
        unsigned char blueShift = format.GetShift(NiPixelFormat::BLUE);
        unsigned char greenShift = format.GetShift(NiPixelFormat::GREEN);
        unsigned char redShift = format.GetShift(NiPixelFormat::RED);
        unsigned int topColour = ((int)(top->g * 255.0f) << greenShift & format.GetMask(NiPixelFormat::GREEN))
                                 + ((int)(top->b * 255.0f) << blueShift & format.GetMask(NiPixelFormat::BLUE))
                                 + ((int)(top->r * 255.0f) << redShift & format.GetMask(NiPixelFormat::RED));
        unsigned int bottomColour =
            ((int)(bottom->g * 255.0f) << greenShift & format.GetMask(NiPixelFormat::GREEN))
            + ((int)(bottom->b * 255.0f) << blueShift & format.GetMask(NiPixelFormat::BLUE))
            + ((int)(bottom->r * 255.0f) << redShift & format.GetMask(NiPixelFormat::RED));
        unsigned int colourMask = format.GetBitsPerPixel() == 24 ? 0xffffff : 0xffffffff;
        for (int y = 0; y < height; y++) {
            if (y < height / 2) {
                for (int x = 0; x < width; x++) {
#ifdef PIRATES_BUGFIX
                    // A pixel narrower than 4 bytes: the 4-byte store reached past the last pixel of the image.
                    memcpy(pixel, &topColour, pixelData->GetPixelStride());
#else
                    *pixel = (*pixel & ~colourMask) | (topColour & colourMask);
#endif
                    pixel = (unsigned int*)((unsigned char*)pixel + pixelData->GetPixelStride());
                }
            } else {
                for (int x = 0; x < width; x++) {
#ifdef PIRATES_BUGFIX
                    memcpy(pixel, &bottomColour, pixelData->GetPixelStride());
#else
                    *pixel = (*pixel & ~colourMask) | (bottomColour & colourMask);
#endif
                    pixel = (unsigned int*)((unsigned char*)pixel + pixelData->GetPixelStride());
                }
            }
        }
    }
    pixelData->MarkAsChanged();
}

NiDirectionalLight* FindDirectionalLight(NiNodePtr root, const char* name) {
    NiDirectionalLight* light = NULL;
    NiAVObject* object = root->GetObjectByName(name);
    if (object != NULL) {
        NiNode* node = NiDynamicCast(NiNode, object);
        if (node != NULL) {
            NiAVObject* child = node->GetAt(0);
            if (child != NULL) {
                light = NiDynamicCast(NiDirectionalLight, child);
            }
        }
    }
    return light;
}

NiAmbientLight* FindAmbientLight(NiNodePtr root) {
    NiAmbientLight* light = NULL;
    if (root != NULL && NiIsKindOf(NiAmbientLight, root)) {
        return NiDynamicCast(NiAmbientLight, root);
    }
    for (unsigned int i = 0; i < root->GetArrayCount(); i++) {
        NiAVObject* child = root->GetAt(i);
        if (child != NULL && NiIsKindOf(NiAmbientLight, child)) {
            light = NiDynamicCast(NiAmbientLight, child);
        }
    }
    return light;
}

void SetLightShaderConstants(NiDirectionalLight* sun, NiAmbientLight* ambient, NiDirectionalLight* fogLight) {
    if (sun != NULL) {
        NiPoint3 direction = sun->GetWorldDirection();
        NiColor colour = sun->GetDiffuseColor();
        NiD3DShaderFactory::UpdateGlobalShaderConstant("f3LightDir", sizeof(direction), &direction);
        NiD3DShaderFactory::UpdateGlobalShaderConstant("f3LightColor", sizeof(colour), &colour);
    }
    if (ambient != NULL) {
        NiColorA colour;
        colour.r = (fogLight->GetDiffuseColor().r * fogLight->GetDimmer()
                    + ambient->GetAmbientColor().r * ambient->GetDimmer()) * 0.5f;
        colour.g = (fogLight->GetDiffuseColor().g * fogLight->GetDimmer()
                    + ambient->GetAmbientColor().g * ambient->GetDimmer()) * 0.5f;
        colour.b = (fogLight->GetDiffuseColor().b * fogLight->GetDimmer()
                    + ambient->GetAmbientColor().b * ambient->GetDimmer()) * 0.5f;
        colour.a = (colour.b + colour.g + colour.r) * (1.0f / 6);
        NiD3DShaderFactory::UpdateGlobalShaderConstant("f4AmbientColor", sizeof(colour), &colour);
        NiColor sparkle(colour.r + colour.r, colour.g + colour.g, colour.b + colour.b);
        for (int i = 0; i < WATER_SPARKLE_COUNT; i++) {
            g_pWater->m_sparkles[i].SetColor(sparkle);
        }
    }
}

void SetTimeOfDay(int timeOfDay) {
    if (g_spTimeOfDay == NULL) {
        return;
    }
    NiColor fogColour(0.0f, 0.0f, 0.0f);
    g_timeOfDay = timeOfDay;
    g_spTimeOfDay->Update(timeOfDay * 0.01f, true);
    NiDirectionalLight* fogLight = FindDirectionalLight(g_spTimeOfDay, "Fog");
    fogColour = fogLight != NULL ? fogLight->GetDiffuseColor() : GetFogColor();
    NiDirectionalLight* skyLight = FindDirectionalLight(g_spTimeOfDay, "Sky");
    if (skyLight != NULL) {
        NiColor skyColour = skyLight->GetDiffuseColor();
        SetSkyColors(&skyColour, &fogColour);
    }
    NiAmbientLight* ambient = FindAmbientLight(g_spTimeOfDay);
    if (ambient != NULL) {
        g_pAmbientLight->SetDimmer(ambient->GetDimmer());
        g_pAmbientLight->SetAmbientColor(ambient->GetAmbientColor());
        g_pAmbientLight->SetDiffuseColor(ambient->GetDiffuseColor());
        g_pAmbientLight->SetSpecularColor(ambient->GetSpecularColor());
    }
    NiDirectionalLight* scene = FindDirectionalLight(g_spTimeOfDay, "Scene");
    if (scene != NULL) {
        g_pSceneLight->SetDimmer(scene->GetDimmer());
        g_pSceneLight->SetAmbientColor(scene->GetAmbientColor());
        g_pSceneLight->SetDiffuseColor(scene->GetDiffuseColor());
        g_pSceneLight->SetSpecularColor(scene->GetSpecularColor());
        g_pSceneLight->SetRotate(scene->GetWorldRotate());
        g_pSceneLight->Update(0.0f, false);
        NiLight* cloudLight = g_pSkyDome->m_spCloudLight;
        // The clouds' light gets the scene light's colours; its dimmer goes to scene light 0 a second time.
        g_pSceneLight->SetDimmer(scene->GetDimmer());
        cloudLight->SetDiffuseColor(scene->GetDiffuseColor());
        cloudLight->SetAmbientColor(scene->GetAmbientColor());
        cloudLight->SetSpecularColor(scene->GetSpecularColor());
        cloudLight->Update(0.0f, false);
        const NiPoint3& direction = g_pSceneLight->GetWorldDirection();
        g_lightDirection.x = direction.x;
        g_lightDirection.y = direction.y;
        g_lightDirection.z = direction.z;
        g_bUpdateEffects = 1;
    }
    SetLightShaderConstants(scene, ambient, fogLight);
}

void SetSkyColors(const NiColor* sky, const NiColor* horizon) {
    NiFogProperty* fog = (NiFogProperty*)g_spSceneRoot->GetProperty(NiProperty::FOG);
    fog->SetFogColor(*horizon);
    UpdateFogShaderConstants();
    g_spRenderer->SetBackgroundColor(*horizon);
    if (g_pSkyDome == NULL) {
        return;
    }
    NiAVObject* lower = g_pSkyDome->GetRoot()->GetObjectByName("Cylinder01:0");
    if (lower != NULL) {
        NiTexturingProperty* texturing = (NiTexturingProperty*)lower->GetProperty(NiProperty::TEXTURING);
        if (texturing != NULL) {
            PaintSkyGradient(NiDynamicCast(NiSourceTexture, texturing->GetBaseTexture()), sky, horizon);
        }
    }
    NiAVObject* upper = g_pSkyDome->GetRoot()->GetObjectByName("Cylinder01:1");
    if (upper != NULL) {
        NiTexturingProperty* texturing = (NiTexturingProperty*)upper->GetProperty(NiProperty::TEXTURING);
        if (texturing != NULL) {
            PaintSkyGradient(NiDynamicCast(NiSourceTexture, texturing->GetBaseTexture()), sky, sky);
        }
    }
}

void ShowSnapPicture() {
    int width = 0;
    int height = 0;
    NiTexturePtr spSnap = LoadInterfaceTexture("SNAP", 0, 0, &width, &height);
    float end = (float)(g_currentScaledInputLogTimeSecs + 1.0f);
#ifdef PIRATES_MODERN
    // Widescreen: the snapshot is the whole screen, so it and the fade cover the whole screen; vanilla draws both over
    // the 640 x 480 HUD, which is the whole screen only at 4:3.
    int screenX;
    int screenY;
    int screenWidth;
    int screenHeight;
    GetHudScreenRect(&screenX, &screenY, &screenWidth, &screenHeight);
#endif
    while (g_currentScaledInputLogTimeSecs <= end) {
#ifdef PIRATES_MODERN
        DrawHudQuad(spSnap, 0, 0, width, height, screenX, screenY, screenWidth, screenHeight, 0xffffffff, 0);
        unsigned int alpha = (int)((1.0f - (end - g_currentScaledInputLogTimeSecs)) * 255.0f);
        DrawHudQuad(NULL, 0, 0, 0, 0, screenX, screenY, screenWidth, screenHeight, alpha << 24, 0);
#else
        DrawHudQuad(spSnap, 0, 0, width, height, 0, 0, g_hudWidth, g_hudHeight, 0xffffffff, 0);
        unsigned int alpha = (int)((1.0f - (end - g_currentScaledInputLogTimeSecs)) * 255.0f);
        DrawHudQuad(NULL, 0, 0, 0, 0, 0, 0, g_hudWidth, g_hudHeight, alpha << 24, 0);
#endif
        RenderFrame(false, 0.0f, NULL);
        Sleep(5);
#ifdef PIRATES_BUGFIX
        // Losing the focus pauses the game, which stops the clock this waits on. The original reads no messages here,
        // so it never hears that the focus is back and fades for good.
        GetRawInput(NULL);
        if (g_bQuitting) {
            break;
        }
#endif
    }
}

void CreateSceneLights() {
    NiAmbientLight* ambient = new NiAmbientLight;
    ambient->SetAmbientColor(NiColor(0.5f, 0.5f, 0.5f));
    ambient->SetSwitch(true);
    ambient->SetDimmer(1.0f);
    ambient->SetDiffuseColor(g_tavernBackgroundColor);
    ambient->SetSpecularColor(g_tavernBackgroundColor);
    g_pAmbientLight = ambient;
    g_pAmbientLight->AttachAffectedNode(g_spSceneRoot);
    g_pAmbientLight->AttachAffectedNode(g_spInterfaceRoot);
    g_pAmbientLight->AttachAffectedNode(g_spBackdropRoot);

    NiDirectionalLight* sun = new NiDirectionalLight;
    sun->SetSwitch(true);
    sun->SetDimmer(1.0f);
    sun->SetAmbientColor(g_tavernBackgroundColor);
    sun->SetDiffuseColor(NiColor::WHITE);
    sun->SetSpecularColor(NiColor::WHITE);
    g_pSceneLight = sun;
    g_pSceneLight->AttachAffectedNode(g_spSceneRoot);
    g_pSceneLight->AttachAffectedNode(g_spInterfaceRoot);
    g_pSceneLight->AttachAffectedNode(g_spBackdropRoot);

    NiMatrix3 turn;
    NiMatrix3 tilt;
    turn.MakeZRotation(0.0f);
    tilt.MakeYRotation(-3.14159265f / 4.0f);  // 45 degrees down
    g_pSceneLight->SetRotate(turn * tilt);
    g_spSceneRoot->AttachChild(g_pSceneLight, true);
    g_spSceneRoot->AttachChild(g_pAmbientLight, true);
    g_pAmbientLight->Update(0.0f, true);
    g_pSceneLight->Update(0.0f, true);
}

void LoadNavLights(const char* iniPath) {
    NiColor ambientColor(0.3f, 0.3f, 0.6f);
    NiColor sunAmbient(0.0f, 0.0f, 0.0f);
    NiColor sunDiffuse(0.9993f, 0.9284f, 0.6939f);
    NiColor sunSpecular(0.9993f, 0.9284f, 0.6939f);
    float tilt = -30.0f;    // degrees about y
    float rotate = -90.0f;  // degrees about z
    float sunDimmer = 0.9f;
    float ambientDimmer = 1.0f;
    char text[128];
    IniFile ini;
    if (ini.Load(iniPath) && ini.SetGroup("NavLights")) {
        ini.GetText("AmbientLightColor", text);
        ParseColorText(text, &ambientColor);
        ini.GetText("DirectionalLightAmbientColor", text);
        ParseColorText(text, &sunAmbient);
        ini.GetText("DirectionalLightDiffuseColor", text);
        ParseColorText(text, &sunDiffuse);
        ini.GetText("DirectionalLightSpecularColor", text);
        ParseColorText(text, &sunSpecular);
        ini.GetFloat("DirectionalLightTilt", &tilt);
        ini.GetFloat("DirectionalLightRotate", &rotate);
        ini.GetFloat("AmbientLightDimmer", &ambientDimmer);
        ini.GetFloat("DirectionalLightDimmer", &sunDimmer);
        g_pAmbientLight->SetDimmer(ambientDimmer);
        g_pAmbientLight->SetAmbientColor(ambientColor);
        g_pSceneLight->SetDimmer(sunDimmer);
        g_pSceneLight->SetAmbientColor(sunAmbient);
        g_pSceneLight->SetDiffuseColor(sunDiffuse);
        g_pSceneLight->SetSpecularColor(sunSpecular);
        NiMatrix3 tiltRotation;
        NiMatrix3 turnRotation;
        tiltRotation.MakeYRotation(tilt * (3.14159265358979323846 / 180.0));
        turnRotation.MakeZRotation(rotate * (3.14159265358979323846 / 180.0));
        g_pSceneLight->SetRotate(turnRotation * tiltRotation);
        g_pSceneLight->Update(0.0f, false);
    }
}
