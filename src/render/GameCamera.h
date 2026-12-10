#ifndef RENDER_GAMECAMERA_H
#define RENDER_GAMECAMERA_H

#include <NiCamera.h>
#include <NiMatrix3.h>

struct D3DXMATRIX;

// The cameras' aspects (width / height), chosen by g_bWidescreen; the modern build uses the screen's own
// (GetScreenAspect) and no flag.
const float WIDESCREEN_ASPECT = 16.0f / 9.0f;
const float STANDARD_ASPECT = 4.0f / 3.0f;

// The game's camera (its vtable keeps NiCamera's type record). Its frustum is set by a field of view across the
// frustum's diagonal (SetCameraFov). Turns and moves can be queued in the pending fields: each Animate takes its
// share of them at their speeds.
class GameCamera : public NiCamera {
public:
    // fieldOfView in degrees; a 4:3 frustum, near 1 and far 10000, looking along +y with +z up.
    explicit GameCamera(float fieldOfView);

    // Draws the scene with the game's renderer.
    void AttachScene(NiNode* scene);
    // Applies the share of the pending turns and moves due after time seconds, then updates the camera.
    void Animate(float time);
    // Moves the camera along its view direction.
    void Dolly(float distance);
    // The part of *remaining due after time seconds at speed per second, taken off *remaining; never more than is
    // left.
    static float TakeStep(float* remaining, float time, float speed);

    // Radians (the dolly: world units) still to go, and how fast per second.
    float m_pendingYaw;  // about the world's z axis
    float m_yawSpeed;
    float m_pendingPitch;  // about the camera's right axis
    float m_pitchSpeed;
    float m_pendingRoll;  // about the view direction
    float m_rollSpeed;
    float m_pendingDolly;  // along the view direction
    float m_dollySpeed;
    NiMatrix3 m_baseRotation;  // the rotation the constructor gave it
};
typedef NiPointer<GameCamera> GameCameraPtr;

// GameCamera::Animate on a camera held as an NiCamera. The world camera (g_spCamera) cannot be declared a GameCamera:
// PushModelCamera makes a model's own NiCamera the world camera too.
inline void AnimateCamera(NiCamera* camera, float time) {
    NiStaticCast(GameCamera, camera)->Animate(time);
}

// The camera's field of view in degrees, across the diagonal of its frustum.
float GetCameraFov(NiCamera* camera);
// Sets the frustum for a field of view of fov degrees across its diagonal and width / height = aspect. In the modern
// build fov is the diagonal of the 4:3 frustum, which the frustum contains (render/Widescreen.h).
void SetCameraFov(NiCamera* camera, float fov, float aspect);
// Sets the near and far planes; a plane given as 0 stays as it is.
void SetCameraClipPlanes(NiCamera* camera, float nearPlane, float farPlane);
// Moves the camera (keeping its rotation) so that its sea point is the target.
void CenterCameraOn(NiCamera* camera, const NiPoint3& target);
// Where the camera's view direction meets sea level (z = 0), going the way that reaches it: the distance is
// |z / direction z|. A view direction with no z is taken as having 0.005.
NiPoint3 GetCameraSeaPoint(NiCamera* camera);
// Direct3D's view matrix for the camera, looking at its sea point.
void GetCameraViewMatrix(NiCamera* camera, D3DXMATRIX* view);
// Direct3D's projection matrix for the camera's frustum.
void GetCameraProjectionMatrix(NiCamera* camera, D3DXMATRIX* projection);
// Whether the bound is not wholly outside any of the camera's six culling planes.
bool IsBoundVisible(NiCamera* camera, const NiBound& bound);

#ifdef PIRATES_MODERN
// The Field of View setting (Config.ini [Modern] FieldOfView, Options > Video Settings), in degrees: the sailing
// camera's horizontal field of view at 4:3 (wider screens see more at the sides, render/Widescreen.h). The original's
// is 40.9 (a 50 degree diagonal), shown as FIELD_OF_VIEW_ORIGINAL. The other gameplay cameras widen in the same
// proportion: each one's tan(fov / 2) is scaled by tan(setting / 2) / tan(FIELD_OF_VIEW_ORIGINAL / 2), so their
// differences (the sneak's views, the sea battle's close-up) stay.
const int FIELD_OF_VIEW_ORIGINAL = 41;
const int FIELD_OF_VIEW_MIN = 35;
const int FIELD_OF_VIEW_MAX = 70;
extern int g_fieldOfView;
// The value clamped to [FIELD_OF_VIEW_MIN, FIELD_OF_VIEW_MAX].
int ToFieldOfView(int degrees);
// A gameplay camera's field of view (heading units, as PlaceCamera takes it) under the setting: sailing, the sea
// battle, the land battle and the sneak. Not the spyglass, the duel, the dance, cutscenes or the interface's models.
int GameplayFov(int fov);
#endif

#endif
