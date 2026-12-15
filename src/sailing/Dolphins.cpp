#include "sailing/Dolphins.h"

#include <stdlib.h>

#include "core/Angles.h"
#include "core/FrameTime.h"
#include "game/GameGlobals.h"
#include "game/GameState.h"
#include "game/ShipSpawn.h"
#include "render/SceneModel.h"
#include "render/Sky.h"
#include "sailing/SailingLoop.h"
#include "sailing/WorldLocations.h"
#include "terrain/LandscapeConfig.h"

// Angles are the full circle in 2^32.
static const int s_dolphinDegree = ANGLE_DEGREES(1);
static const int s_dolphinTenDegrees = ANGLE_DEGREES(10);
static const int s_dolphinCourseSkew = 0xaaaaaaa;  // 15 degrees

static const int s_dolphinMaxWorldRate = 400;
// Each dolphin swims a little deeper than the one before it.
static const int s_dolphinFirstDepth = -165;
static const int s_dolphinDepthStep = 10;
static const int s_dolphinSize = 150;
static const int s_dolphinOpacity = 90;
static const int s_dolphinLeapOpacity = 100;
static const int s_dolphinSurfaceStart = -100;
static const int s_dolphinSurfaceStep = 20;
// A swimming dolphin leaps about once in this many ms.
static const int s_dolphinLeapOdds = 8000;
static const int s_dolphinSplashRepeatMs = 1500;
static const int s_dolphinSplashHeight = 20;
static const int s_dolphinSplashSize = 250;
#ifdef PIRATES_MODERN
// With FIX_SeaLife off, the original's sizes; on, the body at DOLPHIN_MODERN_SIZE and the splash in proportion.
static int GetDolphinSize() {
    return IsFixEnabled(FIX_SeaLife) ? DOLPHIN_MODERN_SIZE : s_dolphinSize;
}
static int GetDolphinSplashSize() {
    return IsFixEnabled(FIX_SeaLife) ? s_dolphinSplashSize * DOLPHIN_MODERN_SIZE / s_dolphinSize : s_dolphinSplashSize;
}
#endif
// Distances in hi units: the dolphins steer for a point behind the flagship and turn away from one ahead of it.
static const int s_dolphinAheadPoint = 333333;
static const int s_dolphinBehindPoint = 500000;
static const int s_dolphinNear = 500000;
static const int s_dolphinFar = 4000000;
static const int s_dolphinGone = 8000000;
static const int s_dolphinLandLookAhead = 1000;  // med units
static const int s_dolphinSpawnOdds = 150;
static const int s_dolphinSpawnDistance = 6000000;
// A group's dolphins start apart by fractions of this (hi units: one map cell).
static const int s_dolphinGroupSpacing = 1000000;
// Within this many cells of land (g_distFromLandMap) a dolphin looks ahead for the shore.
static const int s_dolphinCoastCells = 1;

void UpdateDolphins()
{
    bool noDolphins = true;
#ifdef PIRATES_MODERN
    // The original's g_sailingFrameMs a frame, with the world rate a tick (the original's, eased toward the frame
    // time, made the turn and the swim grow with it twice); the ticks the frame crosses for the steps a tick.
    double ticks = SailingFrameTicks();
    double frameMs = ticks * SAILING_TICK_MS;
    int crossed = SailingTicksCrossed();
    double rate = g_worldRate;
#else
    int rate = g_worldRate;
#endif
    if (rate < 0) {
        rate = 0;
    } else if (rate > s_dolphinMaxWorldRate) {
        rate = s_dolphinMaxWorldRate;
    }
    for (int i = 0; i < DOLPHIN_COUNT; i++) {
        Dolphin& d = g_dolphins[i];
        if (d.x == 0) {
            continue;
        }
        noDolphins = false;
        if (!(g_gameFlags & GF_Paused)) {
#ifdef PIRATES_MODERN
            // Exact (Dolphin's animationMs is a double): whole ms held the poses above 1000 frames a second. The i ms a
            // tick that keep a group's dolphins apart, over the frame's ticks.
            d.animationMs += frameMs + i * ticks;
#else
            d.animationMs += g_sailingFrameMs + i;
#endif
            if (d.surfacing < 0) {
                d.animation = DA_Surface;
#ifdef PIRATES_MODERN
                d.surfacing += s_dolphinSurfaceStep * crossed;
#else
                d.surfacing += s_dolphinSurfaceStep;
#endif
            } else {
                if (d.animation == DA_Surface) {
                    d.animation = DA_Swim;
                } else {
                    if (d.animation != DA_Swim
                        && d.animationMs >= g_dolphinModel.GetAnimationDurationMs(d.animation)) {
                        d.animation = DA_Swim;
                        d.animationMs = 0;
                    }
                    if (d.animation == DA_Swim) {
#ifdef PIRATES_MODERN
                        // The original's odds for a frame of a tick, over the frame's ticks.
                        if (ChanceOverFrame(1.0 / (s_dolphinLeapOdds / ((int)SAILING_TICK_MS + 1)), ticks)) {
#else
                        int odds = s_dolphinLeapOdds / (g_sailingFrameMs + 1);
                        if (odds <= 0 || rand() % odds == 0) {
#endif
                            d.animation = rand() % 2 != 0 ? DA_Leap : DA_LeapSlow;
                            d.animationMs = 0;
                        }
                    }
                    if ((d.animation == DA_Leap || d.animation == DA_LeapSlow)
                        && d.animationMs >= g_dolphinModel.GetAnimationDurationMs(d.animation) / 2
                        && (d.splashMs == 0 || d.splashMs > s_dolphinSplashRepeatMs)) {
                        d.splashMs = 1;
                        d.splashX = d.x;
                        d.splashY = d.y;
                    }
                }
                if (d.animation == DA_Swim) {
                    int dy = g_ships[0].yPosHi - d.y;
                    int dx = g_ships[0].xPosHi - d.x;
                    int ahead = GetRoughDistanceFromComponents(
                        dx + SafeGetAxisAlignedDistance(g_ships[0].heading, s_dolphinAheadPoint),
                        dy + SafeGetAxisAlignedDistance(g_ships[0].heading + ANGLE_QUARTER_TURN,
                                                        s_dolphinAheadPoint));
                    int heading = d.heading;
                    int toward = GetHeadingFromVector(
                        dx - SafeGetAxisAlignedDistance(g_ships[0].heading, s_dolphinBehindPoint),
                        dy - SafeGetAxisAlignedDistance(g_ships[0].heading + ANGLE_QUARTER_TURN,
                                                        s_dolphinBehindPoint));
                    int turn = toward + (i * s_dolphinTenDegrees - heading) - s_dolphinCourseSkew;
                    if (ahead < s_dolphinNear) {
                        if (abs(turn) < ANGLE_QUARTER_TURN) {
#ifdef PIRATES_MODERN
                            d.heading = heading - (int)(frameMs * Sign(turn) * rate / 1000 * s_dolphinDegree / 2);
#else
                            d.heading = heading - g_sailingFrameMs * Sign(turn) * rate / 1000 * s_dolphinDegree / 2;
#endif
                        }
                    } else if (ahead < s_dolphinFar && abs(turn) > s_dolphinTenDegrees) {
#ifdef PIRATES_MODERN
                        d.heading = (int)(Sign(turn) * frameMs * rate / 1000 * s_dolphinDegree / 2) + heading;
#else
                        d.heading = Sign(turn) * g_sailingFrameMs * rate / 1000 * s_dolphinDegree / 2 + heading;
#endif
                    }
                }
                if (d.splashMs != 0) {
                    DrawModelAt(&g_landmarkModels[LANDMARK_MODEL_DOLPHIN_SPLASH], d.splashX / HI_PER_MED,
                                d.splashY / HI_PER_MED, s_dolphinSplashHeight, DirectionToHeading(i), 0, 0, -1,
                                d.splashMs,
#ifdef PIRATES_MODERN
                                GetDolphinSplashSize());
#else
                                s_dolphinSplashSize);
#endif
#ifdef PIRATES_MODERN
                    d.splashMs += frameMs / 2;
#else
                    d.splashMs += g_sailingFrameMs / 2;
#endif
                    if (d.splashMs > (int)(g_landmarkModels[LANDMARK_MODEL_DOLPHIN_SPLASH].m_duration * 1000.0f)) {
                        d.splashMs = 0;
                    }
                }
            }
#ifdef PIRATES_MODERN
            int speed = (int)(rate * 1000000 / 10000 * ticks);
#else
            int speed = rate * 1000000 / 10000;
#endif
            if (d.animation == DA_LeapSlow) {
                speed += speed / -3;
            }
            int heading = d.heading;
            d.x += SafeGetAxisAlignedDistance(heading, speed);
            d.y += SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, speed);
            int xMed = d.x / HI_PER_MED;
            int yMed = d.y / HI_PER_MED;
            if (g_distFromLandMap[xMed / MED_PER_LO * MAP_HEIGHT + yMed / MED_PER_LO] <= s_dolphinCoastCells) {
                if ((int)g_pLandscapeManager->GetGroundHeight(
                        true, (float)(xMed + SafeGetAxisAlignedDistance(heading, s_dolphinLandLookAhead)),
                        (float)(yMed + SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN,
                                                                  s_dolphinLandLookAhead)),
                        false) != 0) {
#ifdef PIRATES_MODERN
                    // Ten degrees a tick over the frame's ticks (once a crossed tick, it turned in 32 Hz jumps).
                    d.heading += (int)(s_dolphinTenDegrees * ticks);
#else
                    d.heading += s_dolphinTenDegrees;
#endif
                }
            }
            if (GetRoughDistanceFromComponents(d.x - g_ships[0].xPosHi, d.y - g_ships[0].yPosHi) > s_dolphinGone) {
                d.x = 0;
            }
        }
        g_dolphinModel
            .Draw(d.x / HI_PER_MED, d.y / HI_PER_MED, s_dolphinFirstDepth - i * s_dolphinDepthStep,
                  MakeEulerRotation(HeadingToRadians(d.heading - ANGLE_HALF_TURN), 0.0f, 0.0f),
#ifdef PIRATES_MODERN
                  GetDolphinSize(),
#else
                  s_dolphinSize,
#endif
                  d.animation, d.animationMs)
            ->SetOpacity((d.animation == DA_Leap || d.animation == DA_LeapSlow) ? s_dolphinLeapOpacity
                                                                                 : s_dolphinOpacity,
                         0);
    }
#ifdef PIRATES_MODERN
    if (noDolphins && ChanceOverFrame(1.0 / s_dolphinSpawnOdds, ticks)) {
#else
    if (noDolphins && rand() % s_dolphinSpawnOdds == 0) {
#endif
        int heading = rand() % 360 * s_dolphinDegree;
        g_dolphins[0].heading = heading;
        g_dolphins[0].x = g_ships[0].xPosHi - SafeGetAxisAlignedDistance(heading, s_dolphinSpawnDistance);
        g_dolphins[0].y =
            g_ships[0].yPosHi - SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, s_dolphinSpawnDistance);
        g_dolphins[0].surfacing = s_dolphinSurfaceStart;
        g_dolphins[0].animation = DA_Surface;
        for (int n = 1; n < rand() % DOLPHIN_COUNT + 1; n++) {
            g_dolphins[n] = g_dolphins[0];
            g_dolphins[n].x += (n & 1) * s_dolphinGroupSpacing / 2;
            g_dolphins[n].y += (n & 2) * s_dolphinGroupSpacing / 4;
            g_dolphins[n].animationMs = rand() % 100;
        }
    }
}
