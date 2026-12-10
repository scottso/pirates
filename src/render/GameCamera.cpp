#include "render/GameCamera.h"

#include <d3dx9math.h>
#include <math.h>

#include "render/Renderer.h"

// Degrees to radians.
#define CAMERA_DEG_TO_RAD (3.14159265358979323846 / 180.0)
// Radians to degrees.
#define CAMERA_RAD_TO_DEG (180.0 / 3.14159265358979323846)
// The constructor's frustum (STANDARD_ASPECT): near and far.
static const float s_gameCameraNear = 1.0f;
static const float s_gameCameraFar = 10000.0f;
// The z of a view direction that has none, for the sea point.
#define LEVEL_VIEW_DIRECTION_Z 0.005f

#ifdef PIRATES_MODERN
int g_fieldOfView = FIELD_OF_VIEW_ORIGINAL;

int ToFieldOfView(int degrees) {
    return degrees < FIELD_OF_VIEW_MIN ? FIELD_OF_VIEW_MIN : degrees > FIELD_OF_VIEW_MAX ? FIELD_OF_VIEW_MAX : degrees;
}

int GameplayFov(int fov) {
    if (g_fieldOfView == FIELD_OF_VIEW_ORIGINAL) {
        return fov;
    }
    double scale = tan(g_fieldOfView * 0.5 * CAMERA_DEG_TO_RAD) / tan(FIELD_OF_VIEW_ORIGINAL * 0.5 * CAMERA_DEG_TO_RAD);
    double half = (double)(unsigned int)fov * (3.14159265358979323846 / 4294967296.0);
    double widened = 2.0 * atan(scale * tan(half));
    return (int)(unsigned int)(widened * (4294967296.0 / (2.0 * 3.14159265358979323846)));
}
#endif

GameCamera::GameCamera(float fieldOfView) {
    m_pendingYaw = 0.0f;
    m_yawSpeed = 0.0f;
    m_pendingPitch = 0.0f;
    m_pitchSpeed = 0.0f;
    m_pendingRoll = 0.0f;
    m_rollSpeed = 0.0f;
    m_pendingDolly = 0.0f;
    m_dollySpeed = 0.0f;
    SetCameraFov(this, fieldOfView, STANDARD_ASPECT);
    SetCameraClipPlanes(this, s_gameCameraNear, s_gameCameraFar);
    SetViewPort(NiRect<float>(0.0f, 1.0f, 1.0f, 0.0f));
    NiMatrix3 rotation(NiPoint3::UNIT_Y, NiPoint3::UNIT_Z, NiPoint3::UNIT_X);
    m_baseRotation = rotation;
    SetRotate(rotation);
}

void GameCamera::AttachScene(NiNode* scene) {
    SetScene(scene);
    SetRenderer(g_spRenderer);
    Animate(0.0f);
}

float GetCameraFov(NiCamera* camera) {
    NiFrustum frustum = camera->GetViewFrustum();
    float width = frustum.m_fRight - frustum.m_fLeft;
    float height = frustum.m_fTop - frustum.m_fBottom;
#ifdef PIRATES_MODERN
    // Widescreen: the fov SetCameraFov was given, the diagonal of the 4:3 frustum inside this one, so that a fov read
    // back and set again does not grow. Vanilla takes the whole frustum's diagonal. Within a rounding error of 4:3 the
    // frustum is taken as it is, which gives vanilla's number.
    float standardWidth = height * STANDARD_ASPECT;
    if (width > standardWidth * 1.0001f) {
        width = standardWidth;
    } else if (width < standardWidth * 0.9999f) {
        height = width / STANDARD_ASPECT;
    }
#endif
    return (float)(atan(sqrt((double)(height * height + width * width)) * 0.5f) * 2.0 * CAMERA_RAD_TO_DEG);
}

void SetCameraFov(NiCamera* camera, float fov, float aspect) {
    NiFrustum frustum = camera->GetViewFrustum();
    float halfDiagonal = (float)tan(fov * 0.5f * CAMERA_DEG_TO_RAD);
#ifdef PIRATES_MODERN
    // Widescreen: fov is the diagonal of the 4:3 frustum at any aspect. A wider frustum keeps that one's height and
    // widens (Hor+), a narrower one keeps its width, so every fov the game sets frames what it framed at 4:3. Vanilla
    // spreads fov over the diagonal of the given aspect's frustum, which would crop a wide screen's top and bottom.
    float angle = (float)atan((double)(1.0f / STANDARD_ASPECT));
    float halfWidth = (float)(cos((double)angle) * halfDiagonal);
    float halfHeight = (float)(sin((double)angle) * halfDiagonal);
    if (aspect > STANDARD_ASPECT) {
        halfWidth = halfHeight * aspect;
    } else if (aspect < STANDARD_ASPECT) {
        halfHeight = halfWidth / aspect;
    }
#else
    float angle = (float)atan((double)(1.0f / aspect));
    float halfWidth = (float)(cos((double)angle) * halfDiagonal);
    float halfHeight = (float)(sin((double)angle) * halfDiagonal);
#endif
    frustum.m_fLeft = -halfWidth;
    frustum.m_fRight = halfWidth;
    frustum.m_fTop = halfHeight;
    frustum.m_fBottom = -halfHeight;
    camera->SetViewFrustum(frustum);
}

void SetCameraClipPlanes(NiCamera* camera, float nearPlane, float farPlane) {
    NiFrustum frustum = camera->GetViewFrustum();
    if (nearPlane != 0.0f) {
        frustum.m_fNear = nearPlane;
    }
    if (farPlane != 0.0f) {
        frustum.m_fFar = farPlane;
    }
    camera->SetViewFrustum(frustum);
}

void GameCamera::Dolly(float distance) {
    NiPoint3 direction;
    GetRotate().GetCol(0, direction);
    SetTranslate(GetTranslate() + direction * distance);
}

float GameCamera::TakeStep(float* remaining, float time, float speed) {
    float step = 0.0f;
    if (*remaining > 0.0f) {
        step = time * speed;
        if (step > *remaining) {
            step = *remaining;
        }
    }
    if (*remaining < 0.0f) {
        step = -(time * speed);
        if (step < *remaining) {
            step = *remaining;
        }
    }
    *remaining -= step;
    return step;
}

void GameCamera::Animate(float time) {
    NiMatrix3 turn;
    if (m_pendingYaw != 0.0f) {
        turn.MakeZRotation(TakeStep(&m_pendingYaw, time, m_yawSpeed));
        SetRotate(turn * GetRotate());
    }
    if (m_pendingPitch != 0.0f) {
        turn.MakeZRotation(TakeStep(&m_pendingPitch, time, m_pitchSpeed));
        SetRotate(GetRotate() * turn);
    }
    if (m_pendingRoll != 0.0f) {
        turn.MakeXRotation(TakeStep(&m_pendingRoll, time, m_rollSpeed));
        SetRotate(GetRotate() * turn);
    }
    if (m_pendingDolly != 0.0f) {
        Dolly(TakeStep(&m_pendingDolly, time, m_dollySpeed));
    }
    Update(time, true);
}

void CenterCameraOn(NiCamera* camera, const NiPoint3& target) {
    NiPoint3 seaPoint = GetCameraSeaPoint(camera);
    camera->SetTranslate(camera->GetTranslate() - seaPoint + target);
}

NiPoint3 GetCameraSeaPoint(NiCamera* camera) {
    NiPoint3 direction;
    camera->GetRotate().GetCol(0, direction);
    NiPoint3 position = camera->GetTranslate();
    if (direction.z == 0.0f) {
        direction.z = LEVEL_VIEW_DIRECTION_Z;
    }
    float distance = (float)fabs((double)(position.z / direction.z));
    return NiPoint3(position.x + direction.x * distance, position.y + direction.y * distance,
        position.z + distance * direction.z);
}

void GetCameraViewMatrix(NiCamera* camera, D3DXMATRIX* view) {
    NiPoint3 seaPoint = GetCameraSeaPoint(camera);
    const NiPoint3& position = camera->GetWorldTranslate();
    D3DXVECTOR3 eye(position.x, position.y, position.z);
    const NiPoint3& upVector = camera->GetWorldUpVector();
    D3DXVECTOR3 up(upVector.x, upVector.y, upVector.z);
    D3DXVECTOR3 at(seaPoint.x, seaPoint.y, seaPoint.z);
    D3DXMatrixLookAtRH(view, &eye, &at, &up);
}

void GetCameraProjectionMatrix(NiCamera* camera, D3DXMATRIX* projection) {
    NiFrustum frustum;
    frustum = camera->GetViewFrustum();
    D3DXMatrixPerspectiveRH(projection, frustum.m_fRight - frustum.m_fLeft, frustum.m_fTop - frustum.m_fBottom,
        frustum.m_fNear, frustum.m_fFar);
}

bool IsBoundVisible(NiCamera* camera, const NiBound& bound) {
    NiPlane* planes = camera->GetCullingPlanes();
    return bound.WhichSide(planes[0]) != NiPlane::NEGATIVE_SIDE &&
        bound.WhichSide(planes[1]) != NiPlane::NEGATIVE_SIDE &&
        bound.WhichSide(planes[2]) != NiPlane::NEGATIVE_SIDE &&
        bound.WhichSide(planes[3]) != NiPlane::NEGATIVE_SIDE &&
        bound.WhichSide(planes[4]) != NiPlane::NEGATIVE_SIDE &&
        bound.WhichSide(planes[5]) != NiPlane::NEGATIVE_SIDE;
}
