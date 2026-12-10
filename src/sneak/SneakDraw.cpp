#include "sneak/SneakDraw.h"

#include <NiBound.h>
#include <NiCamera.h>
#include <NiMatrix3.h>
#include <NiPoint3.h>
#include <stdlib.h>
#include <string.h>

#include "audio/AudioManager.h"
#include "audio/AudioScripts.h"
#include "audio/AudioSystem.h"
#include "audio/GameAudio.h"
#include "core/Angles.h"
#include "core/FrameTime.h"
#include "core/TextFormat.h"
#include "game/GameGlobals.h"
#include "game/ShipSpawn.h"
#include "render/CameraOrbit.h"
#include "render/FrameRender.h"
#include "render/GameCamera.h"
#include "render/HudDraw.h"
#include "render/Renderer.h"
#include "render/SceneLighting.h"
#include "render/SceneModel.h"
#include "render/Sky.h"
#include "render/SneakLighting.h"

int g_sneakCameraHeadingRate;
#ifdef PIRATES_MODERN
double g_sneakCameraTargetRateX;
double g_sneakCameraTargetRateY;
// The fractions of a unit the camera's point and distance moved, carried to the next frame; and of the stalk swing.
static double s_sneakCameraTargetCarryX;
static double s_sneakCameraTargetCarryY;
static double s_sneakCameraDistanceCarry;
static double s_sneakStalkSwingCarry;
#else
int g_sneakCameraTargetRateX;
int g_sneakCameraTargetRateY;
#endif
Sound3D* g_sneakCrewSound;
bool g_sneakCrewSoundPending;
int g_sneakModelSize = 1000;

// The animation time of the houses' torches, set for each block.
static int s_sneakHouseTime;
static char s_sneakNumberText[12];

static const unsigned int s_sneakTextColour = 0xffffffff;
static const int s_sneakLabelSize = 100;

// The point the camera looks at follows the one asked for: StepTurnRate's acceleration and top speed, each step
// taken twice.
static const int s_sneakTargetAcceleration = 1;
static const int s_sneakTargetMaxRate = 20;
// The camera is turned a little to the player's left.
static const int s_sneakCameraHeadingOffset = 0x12f684b;       // 5/3 degree
static const int s_sneakCameraTurnAcceleration = ANGLE_DEGREES(1);
static const int s_sneakCameraMaxTurnRate = ANGLE_DEGREES(5);
// The camera's distance from the player (thousandths of a cell): further back by day than when stalking; when
// running, nearer on the harder levels.
static const int s_sneakCameraNearCells = 8;
static const int s_sneakCameraFarCells = 14;
static const int s_sneakCameraRunCells = 9;                     // - g_difficulty
static const int s_sneakCameraDistanceAcceleration = 20;
static const int s_sneakCameraBackOffRate = 125;
static const int s_sneakCameraCloseInRate = 83;
static const int s_sneakCameraCloseInRunRate = 333;

static const int s_sneakSizePeople = 1100;
static const int s_sneakSizePeopleClose = 1000;
static const int s_sneakSizeTown = 1200;

// Guards further than this (rough distance) are drawn only when the camera sees a bound of this radius round them.
static const int s_sneakGuardNear = 4000;
static const float s_sneakGuardRadius = 1000.0f;
// Townspeople further than this are not drawn.
static const int s_sneakTownspersonFar = 8000;
// A talking townsperson stands this fraction of a cell toward the one it talks to.
static const int s_sneakTalkOffsetDivisor = 10;
// The guard holding the player keeps this far from the player.
static const float s_sneakArrestDistance = 1150.0f;
// A guard turns from its spot animation into a run this far through it.
static const float s_sneakSpotRunFraction = 0.95f;
static const int s_sneakMaxAnimationTime = 0x7fff;

static const int s_sneakStalkSwingStep = 50;

// The crewmen at the exit marker stand a little above the ground, in this animation.
static const int s_sneakExitCrewZ = 10;
static const int s_sneakExitCrewAnimation = 101;

static const int s_sneakGroundCentre = 24000;
static const int s_sneakGroundSize = 23000;

// The Governor's mansion, drawn while the player is within this many cells of the middle of the town on both axes.
static const int s_sneakTownMiddle = 24;
static const int s_sneakMansionNearCells = 11;
static const int s_sneakMansionPosition = 22000;
static const int s_sneakMansionTime = 2000;
static const int s_sneakMansionFirstCell = 20;
static const int s_sneakMansionLastCell = 24;
static const int s_sneakTavernTime = 3000;

// The cells drawn round the point looked at, in each direction: more with the camera further back.
static const int s_sneakViewCells = 8;
static const int s_sneakViewCellsFar = 12;
static const int s_sneakFarCamera = 18000;

// Along the bottom edge, a dock every few cells, below the town.
static const int s_sneakDockSpacing = 4;
static const int s_sneakDockOffsetY = -2750;
static const int s_sneakDockZ = 400;
static const int s_sneakDockSize = 56;                          // + a quarter of g_sneakModelSize
static const float s_sneakDockPitch = 1.5707964f;               // a quarter turn

// Blocks are 3 cells square; their models stand half a cell back from the cell's centre.
static const int s_sneakBlockSize = 3;
static const int s_sneakHalfCell = SNEAK_CELL_SIZE / 2;
static const int s_sneakTallHousesNear = 8;                     // cells from the middle of the town
static const int s_sneakCourtyardTime = 2500;
static const int s_sneakCourtyardSizeLess = 100;
static const int s_sneakFlickerLimit = 15;
static const int s_sneakFlickerPeriod = 5;                      // one block in this many has a torch
static const int s_sneakFlickerFrames = 3;                      // a mask: the flicker steps every fourth frame
static const int s_sneakSignsBelowDifficulty = 4;
static const float s_sneakSignScale = 0.7f;
static const int s_sneakSignOffset = 300;
static const int s_sneakSignZ = 150;
static const int s_sneakHidingPlaceOffset = 1200;
static const int s_sneakHidingPlaceSizeMore = 200;

// The labels over the tavern and the mansion.
static const int s_sneakLabelHeight = 100;
static const int s_sneakTavernLabelX = -1500;
static const int s_sneakTavernLabelY = -500;
static const int s_sneakMansionLabelRaise = 16;

// The camera: placed by PlaceCamera at a point, heading, pitch and field of view.
static const int s_sneakCameraRaise = 500;
// The overview (mode 0): back and up from the point looked at.
static const int s_sneakOverviewBack = 32000;
static const int s_sneakOverviewHeight = 40000;
static const float s_sneakNearPlane = 500.0f;
static const float s_sneakCloseNearPlane = 50.0f;
static const float s_sneakFarPlane = 100000.0f;
static const int s_sneakCloseCameraDistance = 12000;
static const int s_sneakCloseCameraLength = 2000;
static const int s_sneakBoxedCameraLength = 2400;

static const int s_sneakPausedRaise = 12;

static __forceinline NiMatrix3 SneakRotation(int heading)
{
    return MakeEulerRotation(HeadingToRadians(heading), 0.0f, 0.0f);
}

static __forceinline void AddSneakShadow(NiTArray<SceneModel*>& list, SceneModel* drawn)
{
    if (g_pSneakShadows->m_bEnabled) {
        list.AddFirstEmpty(drawn);
    }
}

// The model's animation length in ms, as the stalk and the spot test it.
static __forceinline int SneakAnimationLength(SceneModel* model, int animation)
{
    return (int)(model->GetAnimationDuration(animation) * 1000.0f);
}

// Where a point of the town is on the screen; false when it is not in view.
static __forceinline bool SneakScreenPoint(const NiPoint3& point, int& x, int& y)
{
    float screenX;
    float screenY;
    bool inView = g_spCamera->WorldPtToScreenPt(point, screenX, screenY);
    screenY = 1.0f - screenY;
    x = (int)(g_interfaceWidth * screenX);
    y = (int)(g_interfaceHeight * screenY);
    return inView;
}

static __forceinline void DrawSneakLabel(int x, int y)
{
    g_hudTextSize = s_sneakLabelSize;
    DrawHudText(NULL, g_strBuffer, x, y, s_sneakLabelSize, s_sneakTextColour, HUD_ALIGN_CENTRED, -1, 0);
}

// The torch of a block: a step of -1, 0 or 1, kept within its limits.
static __forceinline void FlickerSneakTorch(int x, int y)
{
    int flicker = rand() % 3 + g_sneakCrowd[x][y] - 1;
    if (flicker < -s_sneakFlickerLimit) {
        flicker = -s_sneakFlickerLimit;
    } else if (flicker > s_sneakFlickerLimit) {
        flicker = s_sneakFlickerLimit;
    }
    g_sneakCrowd[x][y] = (char)flicker;
}

#ifdef PIRATES_MODERN
// A block's torch step, rolled once an update of the original's (the first frame of the update that g_sneakFrame
// stands at) and held on the frames after it in the same update; s_sneakTorchFrame is g_sneakFrame + 1 at the roll.
static signed char s_sneakTorchStep[SNEAK_MAP_SIZE][SNEAK_MAP_SIZE];
static int s_sneakTorchFrame[SNEAK_MAP_SIZE][SNEAK_MAP_SIZE];

static __forceinline void FlickerSneakTorchHeld(int x, int y)
{
    if (s_sneakTorchFrame[x][y] != g_sneakFrame + 1) {
        s_sneakTorchFrame[x][y] = g_sneakFrame + 1;
        s_sneakTorchStep[x][y] = (signed char)(rand() % 3 - 1);
    }
    int flicker = s_sneakTorchStep[x][y] + g_sneakCrowd[x][y];
    if (flicker < -s_sneakFlickerLimit) {
        flicker = -s_sneakFlickerLimit;
    } else if (flicker > s_sneakFlickerLimit) {
        flicker = s_sneakFlickerLimit;
    }
    g_sneakCrowd[x][y] = (char)flicker;
}
#endif

// The block's quarter turn, the same for the four blocks of each 12-cell square.
static __forceinline int SneakBlockTurn(int x, int y)
{
    return (((y - 1) / 4 + (x - 1) / 4) & 3) << 30;
}

// The player, and the stalk animation: played forward while stalking and held at its end, then back.
static __forceinline void DrawSneakPlayer()
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
    SceneModel* drawn = g_sneakPlayerModel->Draw(player.x, player.y, 0, SneakRotation(player.heading + ANGLE_HALF_TURN),
                                                 g_sneakModelSize, player.animation, player.animationTime);
    if (g_sneakStalking
        && g_sneakStalkSwing >= SneakAnimationLength(g_sneakPlayerModel, g_sneakAnimPlayerStalk)) {
        if (player.flags & SPF_RUNNING) {
            g_sneakPlayerModel->SetAnimationTime(SPA_STALK_RUN, player.animationTime);
        } else if (player.animation == g_sneakAnimPlayerWalk) {
            g_sneakPlayerModel->SetAnimationTime(SPA_STALK_WALK, player.animationTime);
        } else if (player.animation == g_sneakAnimPlayerStand || (player.flags & SPF_BACKWARDS)) {
            g_sneakPlayerModel->SetAnimationTime(
                g_sneakAnimPlayerStalk,
                -1 - (int)(g_sneakPlayerModel->GetAnimationDuration(g_sneakAnimPlayerStalk) * -1000.0f));
        }
    } else if (player.animation == g_sneakAnimPlayerKnockOut) {
        g_sneakStalkSwing = 0;
    } else {
#ifdef PIRATES_MODERN
        // The swing's step is per update, over this frame.
        int swingStep = SneakStepsOverFrame(s_sneakStalkSwingStep, FrameTicks(SNEAK_TICK_MS), s_sneakStalkSwingCarry);
#else
        int swingStep = s_sneakStalkSwingStep;
#endif
        if (!g_sneakStalking) {
            if (g_sneakStalkSwing > 0) {
                g_sneakStalkSwing = -g_sneakStalkSwing;
            }
            if (g_sneakStalkSwing < 0) {
                g_sneakStalkSwing += swingStep;
                if (g_sneakStalkSwing > 0) {
                    g_sneakStalkSwing = 0;
                }
            }
        } else if (g_sneakStalkSwing >= 0) {
            g_sneakStalkSwing += swingStep;
        }
        if (g_sneakStalkSwing != 0) {
            int length = SneakAnimationLength(g_sneakPlayerModel, g_sneakAnimPlayerStalk);
            int swing = abs(g_sneakStalkSwing);
            if (swing <= length) {
                g_sneakPlayerModel->SetAnimationTime(g_sneakAnimPlayerStalk, swing);
                goto drawn;
            }
        }
        if (g_sneakStalking) {
            g_sneakPlayerModel->SetAnimationTime(
                g_sneakAnimPlayerStalk,
                -1 - (int)(g_sneakPlayerModel->GetAnimationDuration(g_sneakAnimPlayerStalk) * -1000.0f));
        }
    }
drawn:
    if (g_pSneakShadows->m_bEnabled) {
        g_pSneakShadows->m_pPlayer = drawn;
    }
}

// A guard: far ones only in view; the alert versions of its animations; one that holds the player faces the player
// at arm's length.
static __forceinline void DrawSneakGuard(int i, int mode)
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
    SneakActor& guard = g_sneakActors[i];
    if (guard.active == 0 || mode > SDM_NEAR_CELLS) {
        return;
    }
    if (GetRoughDistanceFromComponents(guard.x - player.x, guard.y - player.y) > s_sneakGuardNear) {
        NiBound bound;
        bound.SetCenterAndRadius(NiPoint3((float)guard.x, (float)guard.y, 0.0f), s_sneakGuardRadius);
        if (!IsBoundVisible(g_spCamera, bound)) {
            return;
        }
    }
    int animation = guard.animation;
    if (animation == g_sneakAnimGuardWalk
        && (guard.alertTime != 0 || (guard.flags & SGF_SUSPICIOUS) || g_sneakAlert != 0)) {
        animation = guard.animation = g_sneakAnimGuardSpot;
        guard.animationTime = 0;
    }
    if (animation == g_sneakAnimGuardSpot) {
        int length = SneakAnimationLength(g_sneakGuardModels[0], g_sneakAnimGuardSpot);
        if (length * s_sneakSpotRunFraction <= guard.animationTime) {
            guard.animationTime = 0;
            animation = guard.animation = g_sneakAnimGuardRun;
        }
    }
#ifdef PIRATES_MODERN
    double time = guard.animationTime;
#else
    int time = guard.animationTime;
#endif
    if (animation == g_sneakAnimGuardLook && (guard.flags & SGF_SUSPICIOUS)) {
        animation = g_sneakAnimGuardLookAlert;
    }
    unsigned int flags = guard.flags;
    int heading = guard.guardHeading;
    if (flags & SGF_ARRESTING) {
        int dx = player.x - guard.x;
        int dy = player.y - guard.y;
        heading = GetHeadingFromVector(dx, dy);
        NiPoint3 toward((float)dx, (float)dy, 0.0f);
        toward.Unitize();
        toward *= s_sneakArrestDistance;
        guard.x = player.x - (int)toward.x;
        guard.y = player.y - (int)toward.y;
    }
    if ((animation == g_sneakAnimGuardTurnLeft || animation == g_sneakAnimGuardTurnRight)
        && (guard.alertTime != 0 || (flags & SGF_SUSPICIOUS) || g_sneakAlert != 0)) {
        animation = animation == g_sneakAnimGuardTurnLeft ? g_sneakAnimGuardTurnLeftAlert
                                                          : g_sneakAnimGuardTurnRightAlert;
    }
    if (time < 0) {
        time = 0;
    } else if (time > s_sneakMaxAnimationTime) {
        time = s_sneakMaxAnimationTime;
    }
    SceneModel* model = g_sneakGuardModels[i];
    SceneModel* drawn = NULL;
    if (model != NULL) {
        model->m_bLightsScene = true;
        drawn = DrawModelAt(model, guard.x, guard.y, 0, heading + ANGLE_HALF_TURN, 0, 0, animation, time,
                             g_sneakModelSize);
    }
    AddSneakShadow(g_pSneakShadows->m_guards, drawn);
    if (g_gameFlags & GF_DebugMode) {
        g_textFormatter.SetText("@NUM", i);
        DrawWorldText(g_strBuffer, s_sneakTextColour, guard.x, guard.y, 100, 0x20000000, 0, 0, 2500, 12, NULL);
    }
    // Looked up and not used.
    if (guard.animation == g_sneakAnimGuardTurnRight) {
        g_sneakGuardModels[0]->GetAnimationDuration(guard.animation);
    }
    if (guard.animation == g_sneakAnimGuardTurnLeft) {
        g_sneakGuardModels[0]->GetAnimationDuration(guard.animation);
    }
}

static __forceinline void DrawSneakExitCrewman(SceneModel* model, int angle)
{
    SceneModel* drawn = model->Draw(g_sneakExitMarkerX * SNEAK_CELL_SIZE, g_sneakExitMarkerY * SNEAK_CELL_SIZE,
                                    s_sneakExitCrewZ, SneakRotation(angle), g_sneakModelSize, s_sneakExitCrewAnimation,
                                    g_currentScaledInputLogTimeMs);
    drawn->SetOpacity(g_sneakExitMarkerFade, 0);
    AddSneakShadow(g_pSneakShadows->m_crew, drawn);
}

// The crewmen waiting at the exit, facing the player (to the nearest quarter turn), and their sound.
static __forceinline void DrawSneakExitCrew()
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
    int heading = GetHeadingFromVector(player.x - g_sneakExitMarkerX * SNEAK_CELL_SIZE,
                                       player.y - g_sneakExitMarkerY * SNEAK_CELL_SIZE);
    int angle = DirectionToHeading((DirectionOfHeading(heading) & 6) - 4);
    DrawSneakExitCrewman(g_sneakExitCrewModels[0], angle);
    DrawSneakExitCrewman(g_sneakExitCrewModels[1], angle);
    DrawSneakExitCrewman(g_sneakExitCrewModels[2], angle);
    if (g_sneakCrewSoundPending) {
        NiPoint3 position = g_sneakExitCrewModels[0]->GetRoot()->GetTranslate();
        if (!GetAudioSystem().IsInitialised()) {
            OutputSoundRemarksF(RL_Info, "The audio manager has not been properly initialized yet", 0);
            g_sneakCrewSoundPending = false;
        } else {
            g_audioManager.PlaySound3D(true, S3D_Town_CrewSneak, NULL, position, -1, -1, -1, -1, -1, &g_sneakCrewSound,
                                       -1.0f);
            g_sneakCrewSoundPending = false;
        }
    } else {
        NiPoint3 position = g_sneakExitCrewModels[0]->GetRoot()->GetTranslate();
        g_audioManager.SetSound3DPosition(true, S3D_Town_CrewSneak, &g_sneakCrewSound, position);
    }
}

// The townspeople near enough; one talking stands a little toward the one it talks to.
static __forceinline void DrawSneakTownspeople(int mode)
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
    for (int i = 0; i < SNEAK_TOWNSPERSON_COUNT; i++) {
        SneakTownsperson& person = g_sneakTownspeople[i];
        if (person.type == 0) {
            continue;
        }
        if (mode != SDM_OVERVIEW
            && GetRoughDistanceFromComponents(person.x - player.x, person.y - player.y) > s_sneakTownspersonFar) {
            continue;
        }
        if (person.partner == SNEAK_NO_PARTNER) {
            g_sneakTownspersonModels[person.type]->Draw(person.x, person.y, 0, SneakRotation(DirectionToHeading(person.direction - 4)),
                                                        g_sneakModelSize, person.animation, person.animationTime);
        } else {
            int facing = (person.direction - 1) & 7;
            g_sneakTownspersonModels[person.type]->Draw(
                g_dirToXOffset[facing] * SNEAK_CELL_SIZE / s_sneakTalkOffsetDivisor + person.x,
                g_dirToYOffset[facing] * SNEAK_CELL_SIZE / s_sneakTalkOffsetDivisor + person.y, 0,
                SneakRotation(DirectionToHeading(facing - 4)), g_sneakModelSize, person.animation, person.animationTime);
        }
    }
}

// A block's corner cell: a house (a tall one near the middle of the town), or a courtyard or a church where the
// block has no building round it; with a house, its decoration or props, and on the easier levels a sign pointing to
// the middle of the town (away from it when escaping from prison).
static __forceinline void DrawSneakBlock(int x, int y, int posX, int posY, int xBlock, int yBlock, int jitter)
{
#ifdef PIRATES_MODERN
    // g_sneakFrame counts the original's updates (sneak/SneakAroundTown.cpp), so the torches flicker for the same
    // share of the time; not while paused, where the frame count stands still and the steps would add up at the frame
    // rate (the update that clears them does not run).
    // The step is rolled once in that update and held: rolled every drawn frame, the torches flickered faster the
    // higher the frame rate.
    if (!g_sneakVariant && !(g_sneakFrame & s_sneakFlickerFrames) && !(g_gameFlags & GF_Paused)) {
        FlickerSneakTorchHeld(x, y);
    }
#else
    if (!g_sneakVariant && !(g_sneakFrame & s_sneakFlickerFrames)) {
        FlickerSneakTorch(x, y);
    }
#endif
    if ((x + y) % s_sneakFlickerPeriod != 0) {
        s_sneakHouseTime = 0;
    } else {
        s_sneakHouseTime = (g_sneakCrowd[x][y] + s_sneakFlickerLimit) * 100;
    }
    if (x == g_sneakTavernCellX && y == g_sneakTavernCellY) {
        SceneModel* drawn =
            g_sneakTownModels[STM_TAVERN]->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0,
                                                SneakRotation(SneakBlockTurn(x, y)), g_sneakModelSize, 0,
                                                s_sneakTavernTime);
        AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
        if (!g_bEscapingPrison) {
            int screenX;
            int screenY;
            if (SneakScreenPoint(NiPoint3((float)(posX + s_sneakTavernLabelX), (float)(posY + s_sneakTavernLabelY),
                                          (float)s_sneakLabelHeight),
                                 screenX, screenY)) {
                g_textFormatter.SetText("Tavern");
                DrawSneakLabel(screenX, screenY);
            }
        }
        return;
    }
    int variant = ((y / 2 + xBlock) & 1) ? 0 : SNEAK_HOUSE_VARIANT_B;
    float angle;
    if (GetRoughDistanceFromComponents(x - s_sneakTownMiddle, y - s_sneakTownMiddle) < s_sneakTallHousesNear
        && ((x + y) & 1)) {
        SceneModel* model = g_sneakTownModels[STM_TALL_HOUSE + variant];
        angle = HeadingToRadians(SneakBlockTurn(x, y) + jitter);
        SceneModel* drawn = model->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0,
                                        MakeEulerRotation(angle, 0.0f, 0.0f), g_sneakModelSize, -1, s_sneakHouseTime);
        AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
    } else {
        bool nearBuilding = false;
        if (g_sneakMap[x][y + 1] == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (g_sneakMap[x - 1][y + 1] == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (g_sneakMap[x + 1][y] == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (SneakMapAt(x + 1, y - 1) == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (SneakMapAt(x, y - 2) == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (SneakMapAt(x - 1, y - 2) == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (g_sneakMap[x - 2][y] == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (SneakMapAt(x - 2, y - 1) == SNEAK_CELL_BUILDING) {
            nearBuilding = true;
        }
        if (((yBlock + xBlock) & 1) || nearBuilding) {
            SceneModel* model = g_sneakTownModels[STM_HOUSE + variant];
            angle = HeadingToRadians(SneakBlockTurn(x, y) + jitter);
            SceneModel* drawn = model->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0,
                                            MakeEulerRotation(angle, 0.0f, 0.0f), g_sneakModelSize, -1,
                                            s_sneakHouseTime);
            AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
        } else {
            int size = g_sneakModelSize - s_sneakCourtyardSizeLess;
            int turn = SneakBlockTurn(x, y);
            s_sneakHouseTime = s_sneakCourtyardTime;
            SceneModel* model = ((x - 1) & 1) ? g_sneakChurchModel : g_sneakCourtyardModel;
            SceneModel* drawn = model->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0, SneakRotation(turn),
                                            size, -1, s_sneakCourtyardTime);
            AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
            return;
        }
    }
    switch ((x + y) / s_sneakBlockSize % 3) {
    case 0: {
        SceneModel* drawn =
            g_sneakTownModels[STM_DECORATION]->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0,
                                                    MakeEulerRotation(angle, 0.0f, 0.0f), g_sneakModelSize, 0, 0);
        AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
        if (g_difficulty < s_sneakSignsBelowDifficulty) {
            int size = (int)(g_sneakModelSize * s_sneakSignScale);
            int direction = GetDirectionFromVector(s_sneakTownMiddle - x, s_sneakTownMiddle - y);
            int turn = g_bEscapingPrison ? -ANGLE_QUARTER_TURN : ANGLE_QUARTER_TURN;
            drawn = g_sneakSignModel->Draw(posX + s_sneakSignOffset, posY + s_sneakSignOffset, s_sneakSignZ,
                                           SneakRotation(DirectionToHeading(direction) - turn), size, 0, 0);
            AddSneakShadow(g_pSneakShadows->m_props, drawn);
        }
        break;
    }
    case 1: {
        SceneModel* drawn =
            g_sneakTownModels[STM_PROPS]->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell, 0,
                                               MakeEulerRotation(angle, 0.0f, 0.0f), g_sneakModelSize, 0, 0);
        AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
        break;
    }
    }
}

// A building cell between corners: the block's wall across the row or the column, with a gap left a street. Where a
// wall faces a street on the other side, a wall the player can climb (the Dutch turn theirs), or across a column a
// blank block with two hiding places by it.
static __forceinline void DrawSneakBlockSide(int x, int y, int posX, int posY, int xInBlock, int yInBlock)
{
    if (!g_sneakVariant) {
        FlickerSneakTorch(x, y);
    }
    if (xInBlock == 1) {
        if (g_sneakMap[x + 1][y] == SNEAK_CELL_BUILDING && g_sneakMap[x - 1][y] == SNEAK_CELL_BUILDING) {
            int side = yInBlock != 0 ? 1 : -1;
            if (SneakMapAt(x, y + side) == SNEAK_CELL_BUILDING) {
                SceneModel* drawn =
                    g_sneakTownModels[STM_BLOCK]->Draw(posX, posY, 0, SneakRotation(yInBlock != 0 ? 0 : ANGLE_HALF_TURN),
                                                       g_sneakModelSize, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
                g_sneakPatrolCost[x][y] = 0;
            } else {
                int turn = (g_cityStats[g_lastCityVisited].nation == NAT_Dutch ? ANGLE_QUARTER_TURN : 0)
                    + (yInBlock != 0 ? 0 : ANGLE_HALF_TURN);
                SceneModel* drawn = g_sneakTownModels[STM_WALL]->Draw(posX, posY, 0, SneakRotation(turn),
                                                                      g_sneakModelSize, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
                g_sneakPatrolCost[x][y] = SNEAK_COST_CLIMBABLE;
            }
        } else {
            g_sneakMap[x][y] = SNEAK_CELL_STREET;
        }
    }
    if (yInBlock == 1) {
        if (g_sneakMap[x][y + 1] == SNEAK_CELL_BUILDING && g_sneakMap[x][y - 1] == SNEAK_CELL_BUILDING) {
            int side = xInBlock != 0 ? 1 : -1;
            if (g_sneakMap[x + side][y] == SNEAK_CELL_BUILDING) {
                SceneModel* drawn =
                    g_sneakTownModels[STM_BLOCK]->Draw(posX, posY, 0, SneakRotation((xInBlock == 0 ? 3 : 1) << 30),
                                                       g_sneakModelSize, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
                g_sneakPatrolCost[x][y] = 0;
            } else {
                SceneModel* drawn =
                    g_sneakTownModels[STM_BLOCK]->Draw(posX, posY, 0, SneakRotation((xInBlock == 0 ? 3 : 1) << 30),
                                                       g_sneakModelSize, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
                g_sneakPatrolCost[x + side][y] = SNEAK_COST_HIDING_PLACE;
                int hideX = side * s_sneakHidingPlaceOffset + posX;
                int hideY = side * SNEAK_CELL_SIZE / 3;
                drawn = g_sneakTownModels[STM_HIDING_PLACE]->Draw(
                    hideX, hideY + posY, 0, SneakRotation((xInBlock != 0 ? 1 : 7) * ANGLE_DEGREES(30)),
                    g_sneakModelSize + s_sneakHidingPlaceSizeMore, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
                drawn = g_sneakTownModels[STM_HIDING_PLACE]->Draw(
                    hideX, posY - hideY, 0, SneakRotation((xInBlock != 0 ? 5 : 11) * ANGLE_DEGREES(30)),
                    g_sneakModelSize + s_sneakHidingPlaceSizeMore, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
            }
        } else {
            g_sneakMap[x][y] = SNEAK_CELL_STREET;
        }
    }
}

// The town round the point looked at (all of it in the overview): docks along the bottom edge, palms outside the
// wall, the blocks; the debug flag numbers the cells.
static __forceinline void DrawSneakCells(int mode, int lookCellX, int lookCellY)
{
    for (int x = 0; x < SNEAK_MAP_SIZE; x++) {
        if (mode == SDM_NEAR_CELLS
            && abs(x - lookCellX) > (g_sneakCameraDistance > s_sneakFarCamera ? s_sneakViewCellsFar : s_sneakViewCells)) {
            continue;
        }
        for (int y = 0; y < SNEAK_MAP_SIZE; y++) {
            if (mode == SDM_NEAR_CELLS
                && abs(y - lookCellY)
                    > (g_sneakCameraDistance > s_sneakFarCamera ? s_sneakViewCellsFar : s_sneakViewCells)) {
                continue;
            }
            int xBlock = x / s_sneakBlockSize;
            int xInBlock = x % s_sneakBlockSize;
            int posX = x * SNEAK_CELL_SIZE;
            int posY = y * SNEAK_CELL_SIZE;
            int yBlock = y / s_sneakBlockSize;
            int yInBlock = y % s_sneakBlockSize;
            int jitter = ((x + y * 2) % 5 - 2) * ANGLE_DEGREES(5) / 4;
            if (y == 0 && x % s_sneakDockSpacing == 0) {
                SceneModel* drawn = g_sneakDockModel->Draw(posX, posY + s_sneakDockOffsetY, x + s_sneakDockZ,
                                                           MakeEulerRotation(s_sneakDockPitch, 0.0f, 0.0f),
                                                           g_sneakModelSize / 4 + s_sneakDockSize, -1,
                                                           g_currentScaledInputLogTimeMs);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
            }
            // The mansion's square is drawn whole.
            if (x <= s_sneakMansionLastCell && x >= s_sneakMansionFirstCell && y <= s_sneakMansionLastCell
                && y >= s_sneakMansionFirstCell) {
                continue;
            }
            if (g_sneakMap[x][y] == SNEAK_CELL_OUTSIDE && ((x + y) & 1)) {
                int size = g_sneakModelSize / 3;
                int turn = (((y - 1) / 4 + (x - 1) / 4) & 3) * ANGLE_DEGREES(30);
                SceneModel* drawn = g_sneakTownModels[STM_PALM]->Draw(posX - s_sneakHalfCell, posY - s_sneakHalfCell,
                                                                      0, SneakRotation(turn), size, -1, 0);
                AddSneakShadow(g_pSneakShadows->m_props, drawn);
            }
            if ((g_gameFlags & GF_DebugMode) && g_sneakMap[x][y] != SNEAK_CELL_BUILDING) {
                int screenX;
                int screenY;
                if (SneakScreenPoint(NiPoint3((float)posX, (float)posY, 1.0f), screenX, screenY)) {
                    g_strBuffer[0] = '\0';
                    strcat(g_strBuffer, _itoa(g_sneakMap[x][y], s_sneakNumberText, 10));
                    DrawSneakLabel(screenX, screenY);
                }
            }
            if (g_sneakMap[x][y] != SNEAK_CELL_BUILDING) {
                continue;
            }
            if (xInBlock == 0 && yInBlock == 0) {
                DrawSneakBlock(x, y, posX, posY, xBlock, yBlock, jitter);
            } else {
                DrawSneakBlockSide(x, y, posX, posY, xInBlock, yInBlock);
            }
        }
    }
}

// The camera: an overview (mode 0); else behind the player, or close in (GF_CloseUpCamera: caught, knocking out,
// climbing), where it looks out of a hiding place or over the player's shoulder from an open side.
static __forceinline void PlaceSneakCamera(int lookX, int lookY, int mode)
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
    int cameraX;
    int cameraY;
    int cameraZ;
    int heading;
    int pitch;
    int fov;
    if (mode == SDM_OVERVIEW) {
        cameraX = lookX - s_sneakOverviewBack;
        cameraY = lookY - s_sneakOverviewBack;
        cameraZ = s_sneakOverviewHeight;
        heading = ANGLE_DEGREES(45);
        pitch = ANGLE_DEGREES(45);
        fov = ANGLE_DEGREES(45);
    } else if (!(g_gameFlags & GF_CloseUpCamera)) {
        SetCameraNearFar(g_spCamera, s_sneakNearPlane, s_sneakFarPlane);
        heading = g_sneakCameraYaw + g_sneakCameraHeading;
        int distance = g_sneakCameraDistance * 5 / 4;
        int across = SafeGetAxisAlignedDistance(ANGLE_DEGREES(140), distance);
        cameraX = g_cameraTargetX - SafeGetAxisAlignedDistance(heading, across);
        cameraY = g_cameraTargetY - SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, across);
        cameraZ = SafeGetAxisAlignedDistance(ANGLE_DEGREES(50), distance) + s_sneakCameraRaise;
        pitch = ANGLE_DEGREES(50);
        fov = ANGLE_DEGREES(33);
    } else {
        SetCameraNearFar(g_spCamera, s_sneakCloseNearPlane, s_sneakFarPlane);
        int direction = DirectionOfHeading(player.heading);
        g_sneakCameraDistance = s_sneakCloseCameraDistance;
        if (player.flags & SPF_HIDING) {
            int cellX = SneakCell(player.x);
            int dx = g_dirToXOffset[direction];
            int dy = g_dirToYOffset[direction];
            int cellY = SneakCell(player.y);
            // Out along the street the hiding place faces, as far as it runs (up to four cells).
            int distance;
            int raise;
            if (SneakMapAt(cellX + dx * 2, cellY + dy * 2) != SNEAK_CELL_STREET) {
                raise = -166;
                distance = 1999;
            } else if (SneakMapAt(cellX + dx * 3, cellY + dy * 3) != SNEAK_CELL_STREET) {
                distance = 2999;
                raise = -333;
            } else if (SneakMapAt(cellX + dx * 4, cellY + dy * 4) != SNEAK_CELL_STREET) {
                distance = 3999;
                raise = -500;
            } else {
                distance = 4999;
                raise = -1000;
            }
            g_sneakCameraDistance = distance;
            heading = g_sneakCameraHeading - ANGLE_DEGREES(10);
            int across = SafeGetAxisAlignedDistance(ANGLE_DEGREES(140), distance);
            cameraX = (player.x + g_cameraTargetX) / 2 - SafeGetAxisAlignedDistance(heading, across);
            cameraY = (player.y + g_cameraTargetY) / 2 - SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, across);
            cameraZ = SafeGetAxisAlignedDistance(ANGLE_DEGREES(50), distance) + raise;
            pitch = ANGLE_DEGREES(50);
            fov = ANGLE_DEGREES(100);
        } else {
            int cellX = SneakCell(player.x);
            int cellY = SneakCell(player.y);
            // The first side round from behind the player that is not a building.
            int side = direction;
            int i;
            for (i = 0; i < 8; i++) {
                if (SneakMapAt(cellX - g_dirToXOffset[side], cellY - g_dirToYOffset[side]) != SNEAK_CELL_BUILDING) {
                    break;
                }
                side = (side + 1) & 7;
            }
            if (i == 8) {
                heading = g_sneakCameraHeading - ANGLE_DEGREES(7.5);
                int across = SafeGetAxisAlignedDistance(ANGLE_DEGREES(135), s_sneakBoxedCameraLength);
                cameraX = (g_cameraTargetX + player.x) / 2 - SafeGetAxisAlignedDistance(heading, across);
                cameraY = (player.y + g_cameraTargetY) / 2 - SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, across);
                cameraZ = SafeGetAxisAlignedDistance(ANGLE_DEGREES(45), s_sneakBoxedCameraLength) + s_sneakCameraRaise;
                pitch = ANGLE_DEGREES(45);
                fov = ANGLE_DEGREES(45);
            } else {
                int turn = abs(direction - side);
                if (turn != 2 && turn != 6) {
                    heading = DirectionToHeading(side);
                } else {
                    // Square to the player: half a direction toward the way it was found.
                    heading = ((i > 2 ? 1 : -1) + side * 2) << 28;
                }
                int across = SafeGetAxisAlignedDistance(ANGLE_DEGREES(123), s_sneakCloseCameraLength);
                cameraX = (g_cameraTargetX + player.x) / 2 - SafeGetAxisAlignedDistance(heading, across);
                cameraY = (player.y + g_cameraTargetY) / 2 - SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, across);
                cameraZ = SafeGetAxisAlignedDistance(ANGLE_DEGREES(33), s_sneakCloseCameraLength) + s_sneakCameraRaise;
                pitch = ANGLE_DEGREES(33);
                fov = ANGLE_DEGREES(70);
            }
        }
    }
#ifdef PIRATES_MODERN
    // The Field of View setting (render/GameCamera.h).
    fov = GameplayFov(fov);
#endif
    PlaceCamera(cameraX, cameraY, cameraZ, heading, pitch, 0, fov);
}

void DrawSneakTown(int lookX, int lookY, int mode)
{
    SneakActor& player = g_sneakActors[SNEAK_PLAYER];
#ifdef PIRATES_MODERN
    // The camera's steps are per update, over this frame (the time of the last frame: RenderFrame below sets this
    // one's), the fractions of a unit carried.
    double ticks = FrameTicks(SNEAK_TICK_MS);
    g_sneakCameraTargetRateX = StepTurnRateFrame(g_cameraTargetX + s_sneakCameraTargetCarryX, lookX,
                                                 g_sneakCameraTargetRateX, s_sneakTargetAcceleration,
                                                 s_sneakTargetMaxRate, 0.0, ticks);
    g_cameraTargetX += SneakStepsOverFrame(g_sneakCameraTargetRateX * 2, ticks, s_sneakCameraTargetCarryX);
    g_sneakCameraTargetRateY = StepTurnRateFrame(g_cameraTargetY + s_sneakCameraTargetCarryY, lookY,
                                                 g_sneakCameraTargetRateY, s_sneakTargetAcceleration,
                                                 s_sneakTargetMaxRate, 0.0, ticks);
    g_cameraTargetY += SneakStepsOverFrame(g_sneakCameraTargetRateY * 2, ticks, s_sneakCameraTargetCarryY);
#else
    int targetX = g_cameraTargetX;
    g_sneakCameraTargetRateX = StepTurnRate(targetX, lookX, g_sneakCameraTargetRateX, s_sneakTargetAcceleration,
                                            s_sneakTargetMaxRate, 0);
    g_cameraTargetX = targetX + g_sneakCameraTargetRateX * 2;
    int targetY = g_cameraTargetY;
    g_sneakCameraTargetRateY = StepTurnRate(targetY, lookY, g_sneakCameraTargetRateY, s_sneakTargetAcceleration,
                                            s_sneakTargetMaxRate, 0);
    g_cameraTargetY = targetY + g_sneakCameraTargetRateY * 2;
#endif
    int cameraHeading = player.heading + s_sneakCameraHeadingOffset;
    g_sneakCameraHeadingRate = StepTurnRate(g_sneakCameraHeading, cameraHeading, g_sneakCameraHeadingRate,
                                            s_sneakCameraTurnAcceleration, s_sneakCameraMaxTurnRate, 0);
    g_sneakCameraHeading = cameraHeading;

    int distance = g_sneakCameraDistance;
    unsigned int flags = player.flags;
    g_gameFlags &= ~GF_CloseView;
    int wanted = g_sneakStalking ? s_sneakCameraNearCells : s_sneakCameraFarCells;
    if (flags & SPF_CLIMBING) {
        g_gameFlags |= GF_CloseUpCamera;
    }
    if (flags & SPF_RUNNING) {
        wanted = s_sneakCameraRunCells - g_difficulty;
    }
    int maxRate;
    if (wanted * SNEAK_CELL_SIZE > distance) {
        maxRate = s_sneakCameraBackOffRate;
    } else {
        maxRate = (flags & SPF_RUNNING) ? s_sneakCameraCloseInRunRate : s_sneakCameraCloseInRate;
    }
#ifdef PIRATES_MODERN
    g_sneakCameraDistanceRate = StepTurnRateFrame(distance + s_sneakCameraDistanceCarry, wanted * SNEAK_CELL_SIZE,
                                                  g_sneakCameraDistanceRate, s_sneakCameraDistanceAcceleration,
                                                  maxRate, 0.0, ticks);
    if (!(g_gameFlags & GF_CloseUpCamera) && !(flags & SPF_KNOCKING_OUT)) {
        g_sneakCameraDistance =
            distance + SneakStepsOverFrame(g_sneakCameraDistanceRate, ticks, s_sneakCameraDistanceCarry);
    }
#else
    g_sneakCameraDistanceRate = StepTurnRate(distance, wanted * SNEAK_CELL_SIZE, g_sneakCameraDistanceRate,
                                             s_sneakCameraDistanceAcceleration, maxRate, 0);
    if (!(g_gameFlags & GF_CloseUpCamera) && !(flags & SPF_KNOCKING_OUT)) {
        g_sneakCameraDistance = distance + g_sneakCameraDistanceRate;
    }
#endif
    int lookCellX = lookX / SNEAK_CELL_SIZE;
    int lookCellY = lookY / SNEAK_CELL_SIZE;
    g_pSneakShadows->ClearFrameLists();
    g_sneakModelSize = (g_gameFlags & GF_CloseUpCamera) ? s_sneakSizePeopleClose : s_sneakSizePeople;

    for (int i = 0; i < SNEAK_ACTOR_COUNT; i++) {
        if (i == SNEAK_PLAYER) {
            DrawSneakPlayer();
        } else {
            DrawSneakGuard(i, mode);
        }
    }
    if (g_sneakExitX != SNEAK_NO_EXIT) {
        DrawSneakExitCrew();
    }
    DrawSneakTownspeople(mode);

    g_sneakModelSize = s_sneakSizeTown;
    SceneModel* ground = g_sneakGroundModel->Draw(s_sneakGroundCentre, s_sneakGroundCentre, 0,
                                                  MakeEulerRotation(0.0f, 0.0f, 0.0f), s_sneakGroundSize, -1, 0);
    if (g_pSneakShadows->m_bEnabled) {
        g_pSneakShadows->m_pGround = ground;
    }
    if (abs(g_sneakPlayerCellX - s_sneakTownMiddle) <= s_sneakMansionNearCells
        && abs(g_sneakPlayerCellY - s_sneakTownMiddle) <= s_sneakMansionNearCells) {
        SceneModel* drawn = g_sneakTownModels[STM_MANSION]->Draw(s_sneakMansionPosition, s_sneakMansionPosition, 1,
                                                                 MakeEulerRotation(0.0f, 0.0f, 0.0f), g_sneakModelSize,
                                                                 -1, s_sneakMansionTime);
        AddSneakShadow(g_pSneakShadows->m_buildings, drawn);
        if (!g_bEscapingPrison) {
            int screenX;
            int screenY;
            // A point off the town's corner, nowhere near the mansion (NOTES 2026-11-13, sneak).
            if (SneakScreenPoint(NiPoint3(-1976.0f, -3976.0f, (float)s_sneakLabelHeight), screenX, screenY)) {
                g_textFormatter.SetText("Mansion");
                DrawSneakLabel(screenX, screenY - s_sneakMansionLabelRaise);
            }
        }
    }
    DrawSneakCells(mode, lookCellX, lookCellY);

    PlaceSneakCamera(lookX, lookY, mode);
    if (g_gameFlags & GF_Paused) {
        g_textFormatter.SetText("Paused");
        DrawHudText(NULL, g_strBuffer, g_hudWidth / 2, g_hudHeight / 2 - s_sneakPausedRaise,
                    g_hudTextSize, s_sneakTextColour, HUD_ALIGN_CENTRED, -1, 0);
    }
    NiPoint3 listener = g_sneakPlayerModel->m_pRoot->GetWorldTranslate();
    RenderFrame(false, 0.0f, &listener);
}
