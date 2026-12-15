#include "sailing/SeaLife.h"

#include <NiGeometry.h>
#include <NiNode.h>
#include <NiPoint3.h>
#include <NiStencilProperty.h>
#include <math.h>
#include <stdlib.h>

#include "core/Angles.h"
#include "core/MathUtil.h"
#include "game/CityQueries.h"
#include "game/GameGlobals.h"
#include "game/GameState.h"
#include "render/SceneGraph.h"
#include "render/SceneModel.h"
#ifdef PIRATES_MODERN
#include "core/FrameTime.h"
#include "sailing/Dolphins.h"
#include "sailing/SailingLoop.h"
#endif

SeaLifeList g_seaLife;

int SeaDolphin::ms_count;
SceneModel* SeaDolphin::ms_pModel;
int SeaGull::ms_count;
SceneModel* SeaGull::ms_pModel;

// The flagship's heading as a unit vector, and the vector to its side; set by UpdateSeaLife each frame.
static NiPoint3 s_flagshipForward;
static NiPoint3 s_flagshipSide;

// The dolphins and their splash are drawn at this size (percent).
#ifdef PIRATES_MODERN
// Fixed, not tested against FIX_SeaLife: a dolphin that dives when it is turned off keeps its size.
static const int s_seaLifeModelSize = DOLPHIN_MODERN_SIZE;
// A gull is drawn larger still: at the original's size it is a speck.
static const int s_gullModelSize = 450;
#else
static const int s_seaLifeModelSize = 150;
#endif
// A leap's splash: started this far (ms) into its animation, drawn until this far.
static const int s_dolphinSplashLeadMs = 500;
static const int s_dolphinSplashEndMs = 1690;

// A dolphin's life (world units, ms). It comes up from s_dolphinStartDepth to s_dolphinSwimDepth, rising and diving
// s_dolphinRiseStep a frame.
static const int s_dolphinStartDepth = -500;
static const int s_dolphinSwimDepth = -130;
static const int s_dolphinRiseStep = 15;
static const int s_dolphinDiveMs = 1800;
static const int s_dolphinMinLifetimeMs = 12000;
static const int s_dolphinLifetimeSpreadMs = 6000;
// It dives away this far from the flagship, or with the flagship this near land (cells, g_distFromLandMap).
static const int s_dolphinLeftBehindDistance = 1000;
static const int s_dolphinNearLandCells = 3;
// Further than this behind, it takes a long leap to catch up; between the leap distances, now and then a leap.
static const int s_dolphinLongLeapDistance = 800;
static const int s_dolphinLeapMinDistance = 100;
static const int s_dolphinLeapMaxDistance = 400;
static const int s_dolphinSlowLeapMaxDistance = 250;
// The leaps' animations: where each splashes and where it ends.
static const int s_dolphinLongLeapSplashMs = 1700;
static const int s_dolphinLongLeapEndMs = 2940;
static const int s_dolphinLeapSplashMs = 900;
static const int s_dolphinLeapEndMs = 1590;
static const int s_dolphinSlowLeapSplashMs = 1700;
static const int s_dolphinSlowLeapEndMs = 2850;
// A swimming dolphin's sideways swerve, at most 15 degrees (heading units).
static const int s_dolphinMaxSwerve = 178956970;

// A gull follows a point s_gullLeadDistance ahead of the flagship and s_gullHeight up, and turns for home once the
// flagship is out at sea (further than s_gullOutAtSeaCells from land).
static const int s_gullLeadDistance = 200;
static const int s_gullHeight = 450;
static const int s_gullOutAtSeaCells = 2;
static const int s_gullHomeReachedDistance = 10;
static const int s_gullCruiseSpeed = 20;
static const int s_gullChaseSpeed = 28;  // closing in, between the near and the far distance
static const int s_gullSwoopMinSpeed = 15;
static const int s_gullFarDistance = 400;
static const int s_gullNearDistance = 150;
static const int s_gullSwoopMaxDistance = 700;
static const unsigned int s_gullSwoopMaxMs = 4000;

// How far the flagship is from land, in map cells (g_distFromLandMap).
static __forceinline int GetFlagshipDistanceFromLand()
{
    return g_distFromLandMap[g_playerXPosLo * MAP_HEIGHT + g_playerYPosLo];
}

SeaLifeList::~SeaLifeList()
{
    while (m_pHead != NULL) {
        SeaLifeNode* node = m_pHead;
        m_pHead = node->next;
        delete node;
    }
}

void ReleaseSeaLife()
{
    while (g_seaLife.m_pHead != NULL) {
        SeaLifeNode* node = g_seaLife.m_pHead;
        g_seaLife.m_pHead = node->next;
        delete node;
    }
}

void SeaLifeList::Remove(SeaCreature* creature)
{
    SeaLifeNode* prev = m_pHead;
    while (prev->next != NULL && prev->next->creature != creature) {
        prev = prev->next;
    }
    if (prev->next->creature == creature) {
        if (creature == m_pTail->creature) {
            m_pTail = prev;
        }
        creature->OnRemove();
        delete creature;
        SeaLifeNode* node = prev->next;
        prev->next = node->next;
        node->next = NULL;
        delete node;
    }
}

void UpdateSeaLife(int* unused)
{
    int degrees = (int)(g_ships[0].heading * (360.0 / 4294967296.0));
    float radians = (float)((450 - degrees) % 360) * 0.0174532924f;
    s_flagshipForward = NiPoint3((float)cos(radians), (float)sin(radians), 0.0f);
    s_flagshipForward.Unitize();
    s_flagshipSide = s_flagshipForward.Cross(NiPoint3::UNIT_Z);

    if (SeaDolphin::ms_count < g_maxDolphins && GetFlagshipDistanceFromLand() > g_dolphinsStartAt
#ifdef PIRATES_MODERN
        && IsFixEnabled(FIX_SeaLife)
        // The original's odds a tick (the sea life steps a tick a frame), over the frame's ticks.
        && (g_dolphinFreq <= 0 || ChanceOverFrame(1.0 / g_dolphinFreq, SailingFrameTicks()))) {
#else
        && (g_dolphinFreq <= 0 || rand() % g_dolphinFreq == 0)) {
#endif
        SeaCreature* dolphin = new SeaDolphin;
        g_seaLife.Append(dolphin);
        dolphin->Start();
    }
    if (SeaGull::ms_count < g_maxGulls && GetFlagshipDistanceFromLand() <= g_gullsEndAt
#ifdef PIRATES_MODERN
        && IsFixEnabled(FIX_SeaLife)
        && (g_gullFreq <= 0 || ChanceOverFrame(1.0 / g_gullFreq, SailingFrameTicks()))) {
#else
        && (g_gullFreq <= 0 || rand() % g_gullFreq == 0)) {
#endif
        SeaCreature* gull = new SeaGull;
        g_seaLife.Append(gull);
        gull->Start();
    }

    SeaLifeNode* node = g_seaLife.m_pHead->next;
    while (node != NULL) {
        node->creature->Update();
        if (node->creature->m_bDone) {
            SeaCreature* done = node->creature;
            node = node->next;
            g_seaLife.Remove(done);
        } else {
            node = node->next;
        }
    }
}

SeaDolphin::SeaDolphin()
{
    if (ms_count == 0) {
        ms_pModel = new SceneModel("dolphin.kfm", SMF_NONE, g_spSetRoot, 0, 0, 0, 0, MODEL_WHITE, 0, 0, 0, 0);
        // The ships' stencil property on the dolphin's geometry.
        NiStencilProperty* stencil = NiStaticCast(NiStencilProperty,
            FindObjectOfType(g_shipTypeModels[0].GetRoot(), &NiStencilProperty::m_RTTI));
        SetPropertyTree(ms_pModel->GetRoot(), stencil, &NiGeometry::m_RTTI, true, true);
        ms_pModel->GetRoot()->UpdateProperties();
    }
    ms_count++;
    m_kind = SCK_Dolphin;
}

SeaDolphin::~SeaDolphin()
{
    if (--ms_count == 0 && ms_pModel != NULL) {
        delete ms_pModel;
    }
}

void SeaDolphin::Start()
{
    m_state = SDS_Surface;
    m_offset.x = (float)(rand() % 300 - 150);
    m_offset.y = (float)(rand() % 300 - 150);
    m_offset.z = s_dolphinStartDepth;
    m_direction = NiPoint3::ZERO;
    m_speed = 0.0f;
    m_heading = g_ships[0].heading + ANGLE_HALF_TURN;
    m_stateStartMs = g_currentScaledInputLogTimeMs;
    m_startMs = g_currentScaledInputLogTimeMs;
    m_lifetimeMs = rand() % s_dolphinLifetimeSpreadMs + s_dolphinMinLifetimeMs;
    m_opacity = 0.0f;
#ifdef PIRATES_BUGFIX
    // Update reads it before any leap sets it: an uninitialised value drew a stray splash or none.
    m_splashStartMs = 0;
    // Read before its own first Update sets it (SDS_Surface steers from it), and by the dolphins listed before it.
    m_position.x = g_ships[0].xPosHi / HI_PER_MED + m_offset.x;
    m_position.y = g_ships[0].yPosHi / HI_PER_MED + m_offset.y;
    m_position.z = 0.0f;
#endif
}

void SeaDolphin::Update()
{
#ifdef PIRATES_MODERN
    // The original's steps a tick (positions, speeds, blends and odds) over the frame's ticks; the states' times are
    // already on the game clock.
    double ticks = SailingFrameTicks();
    float steps = (float)ticks;
#endif
    SeaLifeNode* node = g_seaLife.m_pHead->next;
    rand();
    SeaLifeMs elapsed = g_currentScaledInputLogTimeMs - m_stateStartMs;
    SeaLifeMs sinceSplash = g_currentScaledInputLogTimeMs - m_splashStartMs;
    int playerX = g_ships[0].xPosHi / HI_PER_MED;
    int playerY = g_ships[0].yPosHi / HI_PER_MED;
    switch (m_state) {
    case SDS_Swim: {
        m_opacity = 0.8f;
        NiPoint3 away(m_position.x - playerX, m_position.y - playerY, 0.0f);
        float distance = away.Unitize();
        NiPoint3 toward = -away;
        float ahead = toward * s_flagshipForward;
        NiPoint3 lateral = s_flagshipSide * (s_flagshipSide * away);
        if ((unsigned int)(g_currentScaledInputLogTimeMs - m_startMs) > m_lifetimeMs
            || distance > s_dolphinLeftBehindDistance || GetFlagshipDistanceFromLand() < s_dolphinNearLandCells
#ifdef PIRATES_MODERN
            || !IsFixEnabled(FIX_SeaLife)  // off: dives once swimming; a surfacing or leaping one finishes first
#endif
            ) {
            m_state = SDS_Dive;
            m_stateStartMs = g_currentScaledInputLogTimeMs;
            elapsed = 0;
        } else if (ahead < 0.95 && ahead > 0.0f && distance > s_dolphinLongLeapDistance) {
            m_speed = 15.0f;
            m_state = SDS_LongLeap;
            m_bSplashPending = true;
            m_stateStartMs = g_currentScaledInputLogTimeMs;
            elapsed = 0;
        } else {
            if (distance > s_dolphinLeapMinDistance) {
#ifdef PIRATES_MODERN
                if (distance < s_dolphinLeapMaxDistance && ChanceOverFrame(1.0 / 50, ticks)) {
#else
                if (distance < s_dolphinLeapMaxDistance && rand() % 50 == 0) {
#endif
                    m_speed = 7.5f;
                    m_state = SDS_Leap;
                    m_bSplashPending = true;
                    m_stateStartMs = g_currentScaledInputLogTimeMs;
                    elapsed = 0;
                    break;
                }
#ifdef PIRATES_MODERN
                if (distance < s_dolphinSlowLeapMaxDistance && ChanceOverFrame(1.0 / 100, ticks)) {
#else
                if (distance < s_dolphinSlowLeapMaxDistance && rand() % 100 == 0) {
#endif
                    m_speed = 1.0f;
                    m_state = SDS_LeapSlow;
                    m_bSplashPending = true;
                    m_stateStartMs = g_currentScaledInputLogTimeMs;
                    elapsed = 0;
                    break;
                }
            }
            NiPoint3 apartSum = NiPoint3::ZERO;
            for (; node != NULL; node = node->next) {
                SeaCreature* other = node->creature;
                if (other != this && other->m_kind == SCK_Dolphin) {
                    NiPoint3 apart = m_position - other->m_position;
                    float apartDistance = apart.Unitize();
                    apartSum += apart * (100.0f / apartDistance);
                }
            }
            float inverse = 1.0f / distance;
            NiPoint3 want = away * (inverse * 100.0f) + toward * (distance * 0.002f) + lateral * (inverse * 500.0f)
                + apartSum;
            want.z = 0.0f;
            want.Unitize();
#ifdef PIRATES_MODERN
            m_direction += (want - m_direction) * (float)EaseOverFrame(0.4, ticks);
            m_direction.Unitize();
            if (m_speed < 10.0f) {
                m_speed += 0.5f * steps;
            }
            m_offset += (m_direction * 8.0f - s_flagshipForward * m_speed) * steps;
#else
            m_direction = m_direction * 0.6f + want * 0.4f;
            m_direction.Unitize();
            if (m_speed < 10.0f) {
                m_speed += 0.5;
            }
            m_offset += m_direction * 8.0f - s_flagshipForward * m_speed;
#endif
        }
        break;
    }
    case SDS_Surface: {
        NiPoint3 away(m_position.x - playerX, m_position.y - playerY, 0.0f);
        float distance = away.Unitize();
        NiPoint3 toward = -away;
        NiPoint3 want = away * (300.0f / distance) + toward * (distance * 0.0016666667f);
        want.z = 0.0f;
        want.Unitize();
#ifdef PIRATES_MODERN
        m_direction += (want - m_direction) * (float)EaseOverFrame(0.6, ticks);
        m_direction.Unitize();
        if (m_speed < 7.0f) {
            m_speed += 0.5f * steps;
        }
        m_offset += (m_direction * 8.0f - s_flagshipForward * m_speed) * steps;
        m_offset.z += s_dolphinRiseStep * steps;
#else
        m_direction = m_direction * 0.4f + want * 0.6f;
        m_direction.Unitize();
        if (m_speed < 7.0f) {
            m_speed += 0.5;
        }
        m_offset += m_direction * 8.0f - s_flagshipForward * m_speed;
        m_offset.z += s_dolphinRiseStep;
#endif
        m_opacity = (m_offset.z + 500.0f) * 0.00202020211f;
        if (m_offset.z < s_dolphinSwimDepth) {
            break;
        }
        m_offset.z = s_dolphinSwimDepth;
        m_speed = 5.0f;
        m_state = SDS_Swim;
        break;
    }
    case SDS_Dive:
#ifdef PIRATES_MODERN
        m_offset.z -= s_dolphinRiseStep * steps;
#else
        m_offset.z -= s_dolphinRiseStep;
#endif
#ifdef PIRATES_MODERN
        m_opacity = (float)((s_dolphinDiveMs - elapsed) * 0.000444444449f);
#else
        m_opacity = ((float)s_dolphinDiveMs - elapsed) * 0.000444444449f;
#endif
        if (elapsed > s_dolphinDiveMs) {
            m_bDone = true;
            return;
        }
        break;
    case SDS_LongLeap:
        m_opacity = 1.0f;
#ifdef PIRATES_MODERN
        m_offset += s_flagshipForward * (m_speed * steps);
#else
        m_offset += s_flagshipForward * m_speed;
#endif
        if (m_bSplashPending && elapsed > s_dolphinLongLeapSplashMs) {
            m_splashStartMs = g_currentScaledInputLogTimeMs - s_dolphinSplashLeadMs;
            sinceSplash = s_dolphinSplashLeadMs;
            m_splashPosition = NiPoint3(playerX + m_offset.x, playerY + m_offset.y, m_offset.z);
            m_bSplashPending = false;
        }
        if (elapsed > s_dolphinLongLeapEndMs) {
            m_speed = -5.0f;
            m_state = SDS_Swim;
        }
        break;
    case SDS_Leap:
        m_opacity = 1.0f;
#ifdef PIRATES_MODERN
        m_offset += s_flagshipForward * (m_speed * steps);
#else
        m_offset += s_flagshipForward * m_speed;
#endif
        if (m_bSplashPending && elapsed > s_dolphinLeapSplashMs) {
            m_splashStartMs = g_currentScaledInputLogTimeMs - s_dolphinSplashLeadMs;
            sinceSplash = s_dolphinSplashLeadMs;
            m_splashPosition = NiPoint3(playerX + m_offset.x, playerY + m_offset.y, m_offset.z);
            m_bSplashPending = false;
        }
        if (elapsed > s_dolphinLeapEndMs) {
            m_speed = -5.0f;
            m_state = SDS_Swim;
        }
        break;
    case SDS_LeapSlow:
        m_opacity = 1.0f;
        if (m_bSplashPending && elapsed > s_dolphinSlowLeapSplashMs) {
            m_splashStartMs = g_currentScaledInputLogTimeMs - s_dolphinSplashLeadMs;
            sinceSplash = s_dolphinSplashLeadMs;
            m_splashPosition = NiPoint3(playerX + m_offset.x, playerY + m_offset.y, m_offset.z);
            m_bSplashPending = false;
        }
        if (elapsed > s_dolphinSlowLeapEndMs) {
            m_speed = -5.0f;
            m_state = SDS_Swim;
        }
        break;
    }

    m_position.x = playerX + m_offset.x;
    m_position.y = playerY + m_offset.y;
    // Facing away from the flagship's heading; while swimming, turned up to 15 degrees by how far it heads sideways.
    int target = g_ships[0].heading + ANGLE_HALF_TURN;
    if (m_state == SDS_Swim) {
        target += (int)(s_flagshipSide.z * m_direction.z * s_dolphinMaxSwerve
            + s_flagshipSide.y * m_direction.y * s_dolphinMaxSwerve
            + s_flagshipSide.x * m_direction.x * s_dolphinMaxSwerve);
    }
    double targetDegrees = target * (360.0 / 4294967296.0);
    double headingDegrees = m_heading * (360.0 / 4294967296.0);
    if (targetDegrees > headingDegrees) {
        if (targetDegrees - headingDegrees > 180.0f) {
            headingDegrees += 360.0f;
        }
    } else if (headingDegrees - targetDegrees > 180.0f) {
        targetDegrees += 360.0f;
    }
#ifdef PIRATES_MODERN
    // Eased a tenth a tick over the frame's ticks, in fractions of a degree: the original's whole degrees held the
    // heading still for the small steps of short frames.
    headingDegrees += (targetDegrees - headingDegrees) * EaseOverFrame(0.1, ticks);
    m_heading = (int)(long long)(headingDegrees * (4294967296.0 / 360.0));
#else
    if (targetDegrees > headingDegrees) {
        headingDegrees += (targetDegrees - headingDegrees) * 0.1f;
    } else {
        headingDegrees -= (headingDegrees - targetDegrees) * 0.1f;
    }
    m_heading = (int)((int)headingDegrees * (4294967296.0 / 360.0));
#endif
    SceneModel* drawn = DrawModelAt(ms_pModel, (int)m_position.x, (int)m_position.y, (int)m_offset.z, m_heading, 0,
        0, m_state, elapsed, s_seaLifeModelSize);
    if (m_opacity < 0.99f) {
        drawn->SetOpacity((int)(m_opacity * 100.0f), 0);
    }
    if (m_splashStartMs != 0) {
        if (sinceSplash > s_dolphinSplashEndMs) {
            m_splashStartMs = 0;
            return;
        }
        DrawModelAt(&g_seaLifeSplashModel, (int)m_splashPosition.x, (int)m_splashPosition.y,
            (int)m_splashPosition.z, 0, 0, 0, -1, sinceSplash, s_seaLifeModelSize);
    }
}

SeaGull::SeaGull()
{
    if (ms_count == 0) {
        ms_pModel = new SceneModel("parrot.kfm", SMF_NONE, g_spSetRoot, 0, 0, 0, 0, MODEL_WHITE, 0, 0, 0, 0);
    }
    ms_count++;
    m_kind = SCK_Gull;
}

SeaGull::~SeaGull()
{
    if (--ms_count == 0 && ms_pModel != NULL) {
        delete ms_pModel;
    }
}

void SeaGull::Start()
{
    m_state = SGS_Fly;
    int city = GetClosestCity(g_playerXPosLo, g_playerYPosLo, ALL_NATIONS, ANY_DISTANCE,
        CF_Invisible | CF_NoHarbour | CF_Inland);
    m_position.x = g_cityStats[city].xPosLo * 1000.0f;
    m_position.y = g_cityStats[city].yPosLo * 1000.0f;
    m_position.z = 0.0f;
    m_direction = NiPoint3::ZERO;
    m_speed = s_gullCruiseSpeed;
    m_stateStartMs = g_currentScaledInputLogTimeMs;
    m_startMs = g_currentScaledInputLogTimeMs;
    m_bGoingHome = false;
}

void SeaGull::Update()
{
#ifdef PIRATES_MODERN
    // The original's steps a tick over the frame's ticks, as the dolphin's.
    double ticks = SailingFrameTicks();
    float steps = (float)ticks;
#endif
    SeaLifeNode* node = g_seaLife.m_pHead->next;
#ifdef PIRATES_MODERN
    double elapsed = g_currentScaledInputLogTimeMs - m_stateStartMs;
#else
    unsigned int elapsed = g_currentScaledInputLogTimeMs - m_stateStartMs;
#endif
    NiPoint3 jitter(0.0f, 0.0f, 0.0f);
    int heading = g_ships[0].heading;
    NiPoint3 toPoint = NiPoint3(
        (float)SafeGetAxisAlignedDistance(heading, s_gullLeadDistance) + g_ships[0].xPosHi / HI_PER_MED,
        (float)SafeGetAxisAlignedDistance(heading + ANGLE_QUARTER_TURN, s_gullLeadDistance)
            + g_ships[0].yPosHi / HI_PER_MED,
        s_gullHeight) - m_position;
    float distance = toPoint.Unitize();
    switch (m_state) {
    case SGS_Fly:
        if (m_bGoingHome) {
            NiPoint3 toHome = m_home - m_position;
            if (toHome.Unitize() < s_gullHomeReachedDistance) {
                m_bDone = true;
                return;
            }
#ifdef PIRATES_MODERN
            m_direction += (toHome - m_direction) * (float)EaseOverFrame(0.1, ticks);
#else
            m_direction = m_direction * 0.9f + toHome * 0.1f;
#endif
        } else {
#ifdef PIRATES_MODERN
            // Switched off: goes home at once, as out at sea; near land a gull would never leave.
            if (!IsFixEnabled(FIX_SeaLife)
                || (GetFlagshipDistanceFromLand() > s_gullOutAtSeaCells && ChanceOverFrame(1.0 / 20, ticks))) {
#else
            if (GetFlagshipDistanceFromLand() > s_gullOutAtSeaCells && rand() % 20 == 0) {
#endif
                int city = GetClosestCity(g_playerXPosLo, g_playerYPosLo, ALL_NATIONS, ANY_DISTANCE,
                    CF_Invisible | CF_NoHarbour | CF_Inland);
                m_home.x = (float)(g_cityStats[city].xPosLo * MED_PER_LO);
                m_home.y = (float)(g_cityStats[city].yPosLo * MED_PER_LO);
                m_home.z = 0.0f;
                m_speed = s_gullCruiseSpeed;
                m_bGoingHome = true;
            }
            NiPoint3 steer = NiPoint3::ZERO;
            for (; node != NULL; node = node->next) {
                SeaCreature* other = node->creature;
                if (other != this && other->m_kind == SCK_Gull) {
                    NiPoint3 apart = m_position - other->m_position;
                    float apartDistance = apart.Unitize();
                    steer += apart * (20.0f / apartDistance);
                }
            }
#ifdef PIRATES_MODERN
            if (ChanceOverFrame(1.0 / 50, ticks)) {
#else
            if (rand() % 50 == 0) {
#endif
                float jitterX = (rand() % 20) * 0.1f - 1.0f;
                float jitterY = (rand() % 20) * 0.1f - 1.0f;
                float jitterZ = (rand() % 20) * 0.1f - 1.0f;
                jitter = NiPoint3(jitterX, jitterY, jitterZ);
            }
            steer = toPoint * (distance * 0.004f) + steer + jitter;
#ifdef PIRATES_MODERN
            m_direction += (steer - m_direction) * (float)EaseOverFrame(0.4, ticks);
            if (distance > s_gullFarDistance) {
                m_speed += 0.05f * steps;
#else
            m_direction = m_direction * 0.6f + steer * 0.4f;
            if (distance > s_gullFarDistance) {
                m_speed += 0.05f;
#endif
                if (m_speed > s_gullCruiseSpeed) {
                    m_speed = s_gullCruiseSpeed;
                }
            } else {
                if (distance > s_gullNearDistance) {
#ifdef PIRATES_MODERN
                    m_speed += 0.03f * steps;
#else
                    m_speed += 0.03f;
#endif
                    if (m_speed > s_gullChaseSpeed) {
                        m_speed = s_gullChaseSpeed;
                    }
                }
#ifdef PIRATES_MODERN
                if (ChanceOverFrame(1.0 / 50, ticks)) {
#else
                if (rand() % 50 == 0) {
#endif
                    m_stateStartMs = g_currentScaledInputLogTimeMs;
                    m_state = SGS_Swoop;
                }
            }
            m_heading = g_ships[0].heading;
        }
        break;
    case SGS_Swoop:
        if (distance > s_gullSwoopMaxDistance || elapsed > s_gullSwoopMaxMs) {
            m_state = SGS_Fly;
        } else {
            NiPoint3 swoop = toPoint * (distance * 0.001f);
#ifdef PIRATES_MODERN
            m_direction += (swoop - m_direction) * (float)EaseOverFrame(0.3, ticks);
            if (m_speed > s_gullSwoopMinSpeed) {
                m_speed -= 0.02f * steps;
            }
#else
            m_direction = m_direction * 0.7f + swoop * 0.3f;
            if (m_speed > s_gullSwoopMinSpeed) {
                m_speed -= 0.02f;
            }
#endif
        }
        break;
    }
#ifdef PIRATES_MODERN
    m_position += m_direction * (m_speed * steps);
#else
    m_position += m_direction * m_speed;
#endif
    // X87Ftol: the product is 270 to 630 degrees' worth, past an int.
    int angle = X87Ftol((7.85398149f - atan2(m_direction.y, m_direction.x)) * 57.2957764f * -(4294967296.0 / 360.0));
    DrawModelAt(ms_pModel, (int)m_position.x, (int)m_position.y, (int)m_position.z, ANGLE_HALF_TURN - angle, 0, 0,
        m_state, elapsed,
#ifdef PIRATES_MODERN
        s_gullModelSize);
#else
        s_seaLifeModelSize);
#endif
}
