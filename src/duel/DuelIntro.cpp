#include "duel/DuelIntro.h"

#include <string.h>
#include <windows.h>

#include <NiMain.h>

#include "audio/AudioControl.h"
#include "audio/GameAudio.h"
#include "audio/SceneSounds.h"
#include "core/Angles.h"
#include "core/String.h"
#include "duel/Duel.h"
#include "duel/DuelSetup.h"
#include "game/GameGlobals.h"
#include "game/GameState.h"
#include "game/ShipSpawn.h"
#include "input/Input.h"
#include "render/FTrail.h"
#include "render/FrameRender.h"
#include "render/GameCamera.h"
#include "render/HudDraw.h"
#include "render/InterfaceTexture.h"
#include "render/ModelParts.h"
#include "render/Renderer.h"
#include "render/SceneLighting.h"
#include "render/SceneModel.h"
#include "render/Sky.h"
#include "render/TimedEffects.h"
#include "render/Water.h"
#include "render/Widescreen.h"
#include "ui/MessageBox.h"
#ifdef PIRATES_MODERN
#include "ui/PadLegend.h"
#include "ui/PadSkip.h"
#endif

// The introductions' and endings' sequences of the fighters and the cameras (named after them).
enum eDuelSceneAnim {
    DSA_LoseEscape1 = 200,          // pc_lose_escape01: picked up by another of the player's ships
    DSA_LoseEscape2 = 201,
    DSA_IntroHitGround = 303,       // the pirate's introduction (DUEL_INTRO_PIRATE + 3)
    DSA_IntroFirePistol = 305,
    DSA_IntroHitGround0 = 308,      // ... without pistols
    DSA_IntroFirePistol2 = 309,     // ... with two
    DSA_WinFall = 400,              // pc_win_fall: the first deck
    DSA_WinCheer = 401,
    DSA_LoseHitWall = 500,
    DSA_LosePov = 501,
    DSA_LoseSurrounded = 502,
    DSA_UberWin1 = 621,             // uber_villain_pc_win_s1 .. s9: Montalban on the ramparts
    DSA_UberWin9 = 629,
    DSA_Deck2Win1 = 700,
    DSA_Deck2Win2 = 701,
    DSA_Deck2Lose1 = 800,
    DSA_Deck2Lose2 = 801,
    DSA_Deck3Lose1 = 900,
    DSA_Deck3Lose2 = 901,
    DSA_Deck3Win1 = 1000,
    DSA_Deck3Win2 = 1001,
    DSA_TavernWin1 = 1140,
    DSA_TavernWin2 = 1141,
    DSA_TavernLose = 1150,
    DSA_FountainWin = 1200,
    DSA_FountainLose1 = 1205,
    DSA_FountainLose2 = 1206,
    DSA_RampartsWin1 = 1300,
    DSA_RampartsWinTorch = 1302,
    DSA_RampartsWinExplosion = 1304,
    DSA_RampartsLose1 = 1305,
    DSA_RampartsLose2 = 1306,
    // A top pirate's ending on his crate: shots 1 .. 7 (ending 0), 1 .. 6 and B 7, 8 (ending 2), 1 .. 5 and C 6 .. 10
    // (ending 3).
    DSA_CrateWin1 = 1511,
    DSA_CrateWin5 = 1515,
    DSA_CrateWin6 = 1516,
    DSA_CrateWin7 = 1517,
    DSA_CrateWinB7 = 1527,
    DSA_CrateWinB8 = 1528,
    DSA_CrateWinC6 = 1536,
    DSA_CrateWinC10 = 1540,
};

// Where a body (or the crate) hits the water in an ending: the animation and the time into it.
struct DuelSplash {
    int anim;
    int timeMs;
};

// The win ending's state for its message box background (DrawDuelVictoryBackground).
struct DuelVictoryScene {
    SceneModel* camera;
    SceneModel* stage;
    SceneModel* prop;
    SceneModel* smoke;
    SceneModel* letterbox;
    NiPointer<SceneModel>* fighters;
    NiPointer<SceneModel>* crew;
    NiPointer<SceneModel>* props;
    NiPointer<SceneModel>* duelProps;
    DuelOptions* options;
#ifdef PIRATES_MODERN
    double timeMs;  // exact (whole ms lost up to one a frame and held the poses above 1000 frames a second)
#else
    int timeMs;
#endif
    int anims[2];  // the fighters'
    int cameraAnim;
    int headings[2];
    int x[2];
    int y[2];
};

static DuelSplash s_duelSplashes[] = {
    {DSA_LoseEscape2, 3966}, {DSA_Deck2Lose2, 1900}, {DSA_Deck3Lose1, 1100}, {DSA_WinFall, 1033},
    {DSA_Deck2Win1, 1066}, {DSA_Deck3Win1, 5700}, {DSA_CrateWin7, 2633}, {DSA_CrateWinB8, 3066},
    {DSA_CrateWinC10, 1766}, {-1, -1},
};
static DuelVictoryScene s_duelVictory;

static const double s_duelRadiansPerAngle = 2.0 * 3.14159265358979323846 / 4294967296.0;
static const float s_duelVictoryPitch = -1.5707964f;
static const int s_duelSceneZ = 250;
static const int s_duelSkipKeyEscape = 0x1b;
static const int s_duelSkipKeySpace = 0x20;
static const int s_duelSkipKeyEnter = 0x0d;
// The screen id's flags while the player is thrown out of the tavern.
static const int s_duelDefeatScreenClear = SCREEN_DRAW_SHADOWS;
static const int s_duelDefeatScreenFlag = SCREEN_DRAW_BACKDROP;

static __forceinline bool IsDuelSceneSkipped(int key)
{
#ifdef PIRATES_MODERN
    if (IsPadSkipKey(key)) {
        return true;
    }
#endif
    return key == s_duelSkipKeyEscape || key == s_duelSkipKeySpace || key == s_duelSkipKeyEnter || g_clickButton != 0 ||
           g_bQuitting;
}

// The introduction's animations with the player's pistols: the second shot with two, none without any.
static __forceinline int DuelIntroAnimation(int anim)
{
    if (anim == DSA_IntroFirePistol) {
        if (g_player.specialItems[IT_Pistols] == 2) {
            return DSA_IntroFirePistol2;
        }
    } else if (anim == DSA_IntroHitGround && g_player.specialItems[IT_Pistols] == 0) {
        return DSA_IntroHitGround0;
    }
    return anim;
}

// Starts the duel's music once the introduction's has ended.
static __forceinline void ResumeDuelMusic()
{
    if (g_duelMusic != NULL) {
        g_bDuelMusicPending = false;
    } else if (g_bDuelMusicPending) {
        QueuePlayMusicIfIdle(g_bDuelPirateMusic ? S2D_Duel_BossDuelMusicNeutral : S2D_Duel_Music, true, 1.0f, false, -1,
                             -1, -1, &g_duelMusic, g_duelMusicVariant);
    }
}

// The win ending's models are turned about X by the heading (binary angle).
static __forceinline NiMatrix3 DuelVictoryRotation(int heading)
{
    return MakeEulerRotation((float)(heading * s_duelRadiansPerAngle), 0.0f, 0.0f);
}

static __forceinline char TavernNationLetter()
{
    int nation = g_duelOpponentNation;
    if (nation < 0) {
        nation = 0;
    } else if (nation > 3) {
        nation = 3;
    }
    return "sefd"[nation];
}

// Moves the drawn copy's root under another node.
static __forceinline void MoveSceneModelTo(SceneModel* model, NiNode* parent)
{
    model->m_pParent->DetachChild(model->GetRoot());
    model->m_pParent = parent;
    model->m_pParent->AttachChild(model->GetRoot(), true);
}

static __forceinline void StopSwordTrail(SceneModel* model)
{
    FTrail* trail = model->m_pTrail;
    if (trail != NULL && trail->m_bOn) {
        if (trail->m_bOn) {
            trail->m_bOn = false;
        }
    }
}

bool PlayDuelIntro(int anim, unsigned int parts, SceneModel* camera, SceneModel* scene, SceneModel* prop,
                   NiPointer<SceneModel>* fighters, int intro, const char* text)
{
    bool played = true;
    if (g_bQuitting) {
        return false;
    }
    PushSceneCamera(camera, "Camera All");
    SetCameraNearFar(g_spCamera, 1.0f, 100000.0f);
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, -1078.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
    SceneModelPtr letterbox = CreateLetterbox();
    PreloadDuelIntro(anim, parts, camera, fighters);
#ifdef PIRATES_MODERN
    PadLegendScope legend("<A> Skip");
#endif
    if (intro != -1) {
        PlayDuelPhaseMusic(intro, 1, -1, -1);
        StartPreparedMusic();
    }
    for (int part = anim; part < anim + 16; part++) {
        if (!(parts & (1 << (part - anim)))) {
            continue;
        }
        int animation = DuelIntroAnimation(part);
#ifdef PIRATES_MODERN
        // Exact ms into the animations: whole ones held the pose above 1000 frames a second.
        double timeMs = 0.0;
#else
        int timeMs = 0;
#endif
        int length = (int)(camera->GetAnimationDuration(animation) * 1000.0f);
#ifdef PIRATES_MODERN
        double start = g_currentScaledInputLogTimeMs;
#else
        int start = (int)(g_currentScaledInputLogTimeSecs * 1000.0f);
#endif
        if (length > 0) {
            do {
                int key = GetRawInput(NULL);
                if (IsDuelSceneSkipped(key)) {
                    if (g_bMusicPlaying) {
                        ReleaseSound2D(&g_musicSound);
                        g_bMusicPlaying = false;
                    }
                    part = anim + 16;
                    played = false;
                    ResumeDuelMusic();
                    break;
                }
                ResumeDuelMusic();
                if (prop != NULL) {
                    prop->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, animation, timeMs);
                }
                scene->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, animation, timeMs);
                if (fighters[0]->GetAnimation(animation) != NULL) {
                    fighters[0]->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, animation, timeMs);
                }
                if (fighters[1]->GetAnimation(animation) != NULL) {
                    fighters[1]->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, animation, timeMs);
                }
                camera->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, -1, 0);
                camera->SetAnimationTime(animation, timeMs);
                camera->Animate();
                camera->m_bDrawn = false;
                SetCameraNearFar(g_spCamera, 1.0f, 100000.0f);
                DrawLetterbox(letterbox);
                if (text != NULL && *text != '\0') {
                    DrawLetterboxCaption(text);
                }
                RenderFrame(0, 0.0f, NULL);
#ifndef PIRATES_MODERN
                Sleep(5);
#endif
                UpdateDuelSounds();
#ifdef PIRATES_MODERN
                timeMs = g_currentScaledInputLogTimeMs - start;
#else
                timeMs = -start - (int)(g_currentScaledInputLogTimeSecs * -1000.0f);
#endif
            } while (timeMs < length);
        }
    }
    PopCamera();
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, -250.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
    return played;
}

void DrawDuelVictoryBackground()
{
    s_duelVictory.timeMs += g_elapsedScaledInputLogTimeMs;
    if (s_duelVictory.anims[0] == DSA_UberWin9) {
        s_duelVictory.timeMs = s_duelVictory.camera->GetAnimationDurationMs(s_duelVictory.cameraAnim) - 1;
    }
    if (s_duelVictory.prop != NULL) {
        DrawModelAt(s_duelVictory.prop, 0, 0, s_duelSceneZ, ANGLE_THREE_QUARTER_TURN, 0, 0, 0, s_duelVictory.timeMs,
                    100);
    }
    SceneModel* stage = s_duelVictory.stage->Draw(0, 0, s_duelSceneZ,
                                                  MakeEulerRotation(s_duelVictoryPitch, 0.0f, 0.0f), 100, 0,
                                                  s_duelVictory.timeMs);
    if (g_duelLocation == DST_Tavern) {
        SetDuelShadowPoints(7, s_duelVictory.fighters, stage, s_duelVictory.crew, NULL);
    }
    if (s_duelVictory.smoke != NULL) {
        DrawModelAt(s_duelVictory.smoke, 0, 0, s_duelSceneZ, ANGLE_THREE_QUARTER_TURN, 0, 0, 0, s_duelVictory.timeMs,
                    100);
    }
    for (int i = 0; i < 2; i++) {
        if (s_duelVictory.fighters[i]->GetAnimation(s_duelVictory.anims[i]) != NULL) {
            DrawModelAt(s_duelVictory.fighters[i], s_duelVictory.x[i], s_duelVictory.y[i], s_duelSceneZ,
                        s_duelVictory.headings[i] + ANGLE_THREE_QUARTER_TURN, 0, 0, s_duelVictory.anims[i],
                        s_duelVictory.timeMs, 100);
        }
    }
    for (int i = 0; i < 3; i++) {
        if (s_duelVictory.props[i] != NULL) {
            s_duelVictory.props[i]->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(s_duelVictoryPitch, 0.0f, 0.0f), 100,
                                         s_duelVictory.anims[0], s_duelVictory.timeMs);
        }
    }
    // The camera stays on the last frame of its animation.
    SceneModel* camera = s_duelVictory.camera;
    int cameraAnim = s_duelVictory.cameraAnim;
    float length = camera->GetAnimationDuration(cameraAnim);
    camera->Draw(0, 0, s_duelSceneZ, MakeEulerRotation(s_duelVictoryPitch, 0.0f, 0.0f), 100, -1, 0);
    camera->SetAnimationTime(cameraAnim, -1 - (int)(length * -1000.0f));
    camera->Animate();
    camera->m_bDrawn = false;
    DrawLetterbox(s_duelVictory.letterbox);
    // The darkened band the text sits on.
    int textHeight = (int)GetHudTextHeight(NULL, s_duelVictory.options->text1.m_chars);
    int y = ((g_hudHeight - g_hudHeight / 32 - textHeight) & ~1) - 16;
#ifdef PIRATES_MODERN
    // Widescreen: the band spans the whole screen; vanilla's spans the 640 HUD units (one more each side).
    int screenX;
    int screenY;
    int screenWidth;
    int screenHeight;
    GetHudScreenRect(&screenX, &screenY, &screenWidth, &screenHeight);
    for (int i = 0; i < 5; i++) {
        DrawHudQuad(NULL, 0, 0, 0, 0, screenX - 1, y, screenWidth + 2, textHeight + 18, 0xff000000,
                 HQF_NO_ALPHA_TOP_LEFT | HQF_NO_ALPHA_TOP_RIGHT);
    }
#else
    for (int i = 0; i < 5; i++) {
        DrawHudQuad(NULL, 0, 0, 0, 0, -1, y, g_hudWidth + 2, textHeight + 18, 0xff000000,
                 HQF_NO_ALPHA_TOP_LEFT | HQF_NO_ALPHA_TOP_RIGHT);
    }
#endif
}

int RandomPirateEnding()
{
    int beaten = 0;
    for (int i = 1; i < TOP_PIRATE_COUNT; i++) {
        if (g_topPirates[i].goldPlundered == 0) {
            beaten++;
        }
    }
    int lowest[TOP_PIRATE_COUNT - 1] = {0, 0, 0, 1, 0, 0, 0, 0, 2};
    int highest[TOP_PIRATE_COUNT - 1] = {0, 0, 0, 1, 1, 1, 2, 2, 2};
    int low = lowest[beaten];
    int range = highest[beaten] - low + 1;
    int ending = low + (range > 0 ? rand() % range : 0);
    if (ending != 0) {
        ending++;
    }
    return ending;
}

void PlayDuelVictory(SceneModel* camera, SceneModel* stage, SceneModel* prop, SceneModel* smoke,
                     NiPointer<SceneModel>* fighters, NiPointer<SceneModel>* crew, NiPointer<SceneModel>* props,
                     NiPointer<SceneModel>* duelProps, DuelOptions* options)
{
    int heading = ANGLE_THREE_QUARTER_TURN;
    bool splashed = false;
    bool skipped = false;
    if (g_bQuitting) {
        return;
    }
    if (options != NULL && !(options->pirateEnding >= 0 && options->pirateEnding <= 3)) {
        options->pirateEnding = -1;
    }
    g_pWater->SetRotation(0, 0, 0);
    g_pWater->SetHeight(0);
    QueuePlaySound3D(g_duelOpponentSounds * DUEL_SOUND_OPPONENT_SET + DUEL_SOUND_OPPONENT_HIT,
                     fighters[1]->GetRoot()->GetTranslate(), -1, -1, -1, -1, NULL,
                     -1.0f, -1);
    QueuePlaySound3D(S3D_Duel_ThrustHit, fighters[1]->GetRoot()->GetTranslate(), -1, -1, -1, -1, NULL, -1.0f, -1);
    PushSceneCamera(camera, "Camera All");
    SetCameraNearFar(g_spCamera, 2.0f, 110000.0f);
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, -828.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
    if (g_duelLocation <= DST_ShipDeck3) {
        stage->SetLightSet(2);
    }
    if (g_duelLocation == DST_Ramparts) {
        heading = 0;
    }
    SceneModelPtr letterbox = CreateLetterbox();
    SceneModelPtr bodySplash =
        new SceneModel("fx_splash_body_in_water.nif", 0, g_spCutsceneRoot, 0, 0, 0, 0, -1, 0, 0, 0, 0);
    bodySplash->SetZBuffer(true, false);
    SceneModelPtr crateSplash = new SceneModel("fx_splash_crate.nif", 0, g_spCutsceneRoot, 0, 0, 0, 0, -1, 0, 0, 0, 0);
    crateSplash->SetZBuffer(true, false);
    int first = DSA_WinFall;
    int last = DSA_WinCheer;
    switch (g_duelLocation) {
    case DST_ShipDeck2:
        first = DSA_Deck2Win1;
        last = DSA_Deck2Win2;
        break;
    case DST_ShipDeck3:
        first = DSA_Deck3Win1;
        last = DSA_Deck3Win2;
        break;
    case DST_GardenFountain:
    case DST_GardenPool:
        first = DSA_FountainWin;
        last = DSA_FountainWin;
        break;
    case DST_Tavern:
        first = DSA_TavernWin1;
        last = DSA_TavernWin2;
        if (options != NULL && options->text1.Length() != 0) {
            last = DSA_TavernWin1;
        }
        break;
    case DST_Ramparts:
        first = DSA_RampartsWin1;
        last = DSA_RampartsWinExplosion;
        if (g_duelOpponentLevel >= 5) {
            first = DSA_UberWin1;
            last = DSA_UberWin9;
        }
        break;
    }
    int ending = 0;
    if (g_duelIntro == DUEL_INTRO_PIRATE) {
        if (!g_bDuelUberVillain) {
            if (options != NULL && options->pirateEnding != -1) {
                ending = options->pirateEnding;
            } else {
                ending = RandomPirateEnding();
            }
            first = DSA_CrateWin1;
            last = DSA_CrateWin7;
            if (ending == 2) {
                last = DSA_CrateWin6;
            } else if (ending == 3) {
                last = DSA_CrateWin5;
            }
            // Recorded for the career page's replay, unless this is the replay.
            int pirate = g_ships[g_battleEnemyShip].stock.topPirate.topPirateOwner;
            if ((options == NULL || options->pirateEnding == -1) && (pirate >= 1 && pirate <= 10)) {
                TopPirate& record = g_topPirates[pirate];
                record.flags = record.flags & ~(TPF_PirateEnding0 | TPF_PirateEnding2 | TPF_PirateEnding3 |
                                                TPF_DeckAtNoon | TPF_DeckAtSunset | TPF_DeckAtNight);
                record.flags = record.flags | (ending == 0   ? TPF_PirateEnding0
                                               : ending == 2 ? TPF_PirateEnding2
                                                             : TPF_PirateEnding3);
                int light;
                if (g_timeOfDay >= DUEL_DAY_START && g_timeOfDay < DUEL_SUNSET_START) {
                    light = DL_Noon;
                } else if (g_timeOfDay >= DUEL_SUNSET_START && g_timeOfDay < DUEL_NIGHT_START) {
                    light = DL_Sunset;
                } else {
                    light = DL_Night;
                }
                switch (light) {
                case DL_Noon:
                    record.flags = record.flags | TPF_DeckAtNoon;
                    break;
                case DL_Sunset:
                    record.flags = record.flags | TPF_DeckAtSunset;
                    break;
                case DL_Night:
                    record.flags = record.flags | TPF_DeckAtNight;
                    break;
                }
            }
        } else {
            last = DSA_WinFall;
        }
    }
    PreloadDuelAnimations(first, last, camera, fighters, props);
    if (ending == 2) {
        PreloadDuelAnimations(DSA_CrateWinB7, DSA_CrateWinB8, camera, fighters, props);
    } else if (ending == 3) {
        PreloadDuelAnimations(DSA_CrateWinC6, DSA_CrateWinC10, camera, fighters, props);
    }
    SceneModelPtr torchFire;
    SceneModelPtr explosion;
    SceneModelPtr barrelFire;
    bool barrelFired = false;
    bool exploded = false;
    if (g_duelLocation == DST_Ramparts) {
        torchFire = new SceneModel(g_spActorRoot, "fx_ramparts_thrown_torch_fire.nif", 0, 0, 0, 0, -1, 0, 0, 0, 0, 0);
        explosion =
            new SceneModel(g_spActorRoot, "fx_Rampart_full_screen_explosion.nif", 0, 0, 0, 0, -1, 0, 0, 0, 0, 0);
        barrelFire = new SceneModel(g_spActorRoot, "fx_rampart_dueling_pc_win_barrel_fire.nif", 0, 0, 0, 0, -1, 0,
                                    0, 0, 0, 0);
    }
    SceneModel* opponent = NULL;
    float splashZ;
    WaitForBackgroundLoads();
    PlayDuelPhaseMusic(-1, 3, first, ending);
#ifdef PIRATES_MODERN
    PadLegendScope legend("<A> Skip");
#endif
    StartPreparedMusic();
again:
    for (int anim = first; anim <= last; anim++) {
#ifdef PIRATES_MODERN
        // Exact ms into the animations: whole ones held the pose above 1000 frames a second.
        double timeMs = 0.0;
#else
        int timeMs = 0;
#endif
        int length = (int)(camera->GetAnimationDuration(anim) * 1000.0f);
#ifdef PIRATES_MODERN
        double start = g_currentScaledInputLogTimeMs;
#else
        int start = (int)(g_currentScaledInputLogTimeSecs * 1000.0f);
#endif
        g_gameFlags &= ~GF_Paused;
        if (length <= 0) {
            continue;
        }
        do {
            int key = GetRawInput(NULL);
            if (IsDuelSceneSkipped(key)) {
                StopPreparedMusic(true, true, -1.0f);
                anim = last + 1;
                skipped = true;
                break;
            }
            if (prop != NULL) {
                prop->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
            }
            SceneModel* drawnStage = stage->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, 0, timeMs);
            if (g_duelLocation == DST_Tavern) {
                SetDuelShadowPoints(7, fighters, drawnStage, crew, NULL);
            }
            if (smoke != NULL) {
                smoke->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, 0, timeMs);
            }
            if (fighters[0]->GetAnimation(anim) != NULL) {
                fighters[0]->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
            }
            if (fighters[1]->GetAnimation(anim) != NULL) {
                opponent = fighters[1]->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
            }
            for (int i = 0; i < 3; i++) {
                if (props[i] != NULL) {
                    props[i]->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
                }
            }
            if (g_duelLocation == DST_Ramparts && anim == DSA_RampartsWinTorch) {
                // The torch thrown into the barrel: its fire moves with the prop, the barrel catches three
                // quarters in.
                int fireMs = (int)(fighters[0]->GetAnimationDuration(DSA_RampartsWinTorch) * 1000.0f);
                if (timeMs == 0) {
                    RemoveTimedEffectsAttachedTo(&g_timedEffects,
                                                 stage->GetRoot()->GetObjectByName("dummy_fx_torchfire_01"));
                    NiAVObject* torch = stage->GetRoot()->GetObjectByName("r_torch_01");
                    if (torch != NULL) {
                        torch->SetAppCulled(true);
                    }
                    if (torchFire != NULL) {
                        NiAVObject* node = props[1]->GetRoot()->GetObjectByName("dummy_fx_torchfire");
                        if (node != NULL && NiIsKindOf(NiNode, node)) {
                            AddTimedEffect(&g_timedEffects, torchFire, node, 0, 0, 0, 0, 0, 0, 100, fireMs, 100, -1);
                        }
                    }
                } else if (timeMs >= fireMs * 3 / 4 && !barrelFired) {
                    PlayEffectAtNode(stage, "dummy_fx_rampart_dueling_pc_win_barrel_fire", barrelFire, fireMs, 100,
                                     100);
                    barrelFired = true;
                }
            } else if (g_duelLocation == DST_Ramparts && anim == DSA_RampartsWinExplosion) {
                if (timeMs == 0) {
                    PlayEffectAtNode(stage, "dummy_fx_Rampart_full_screen_explosion", explosion,
                                     (int)(fighters[0]->GetAnimationDuration(DSA_RampartsWinExplosion) * 1000.0f), 100,
                                     100);
                    exploded = true;
                }
            } else {
                if (anim == DSA_WinFall || anim == DSA_Deck2Win1 || anim == DSA_Deck3Win1 || anim == DSA_CrateWin7 ||
                    anim == DSA_CrateWinB8 || anim == DSA_CrateWinC10) {
                    // The opponent goes overboard: the splash where he meets the water, then he fades as he sinks.
                    for (DuelSplash* splash = s_duelSplashes; splash->anim != -1; splash++) {
                        if (splash->anim != anim) {
                            continue;
                        }
                        opponent->Animate();
                        NiAVObject* pelvis = opponent->GetRoot()->GetObjectByName("Bip01 Pelvis");
                        if (pelvis == NULL) {
                            continue;
                        }
                        NiPoint3 position = pelvis->GetWorldTranslate();
                        if (!splashed) {
                            if (timeMs < splash->timeMs) {
                                continue;
                            }
                            splashZ = position.z;
                            SceneModel* effect =
                                anim == DSA_CrateWinC10 ? (SceneModel*)crateSplash : (SceneModel*)bodySplash;
                            AddTimedEffect(&g_timedEffects, effect, NULL, (int)position.x, (int)position.y,
                                           (int)position.z, 0, 0, 0, 100, (int)(effect->m_duration * 1000.0f), 100,
                                           -1);
                            QueuePlaySound2D(S2D_Duel_DuelSplash, -1, -1, -1, NULL, -1.0f, -1);
                            splashed = true;
                        }
                        int opacity = (int)(100.0f - (splashZ - position.z) * 0.5f);
                        if (opacity <= 0) {
                            opacity = 0;
                        }
                        if (opacity > 100) {
                            opacity = 100;
                        }
                        opponent->SetOpacity(opacity, 0);
                    }
                }
                if (anim == DSA_WinCheer) {
                    // The crew cheering.
                    for (int i = DCA_WinCelebrate1, y = -50; y <= 50; y += 25, i++) {
                        SceneModel* man = crew[i % 3];
                        if (man != NULL) {
                            man->Draw(g_duelRaisedShiftX * -3 / 2, y, g_duelRaisedHeight, DuelVictoryRotation(-heading),
                                      100, i, timeMs);
                        }
                    }
                } else if (anim == DSA_Deck2Win2) {
                    for (int i = DCA_WinCelebrate1, y = -50; y <= 50; y += 25, i++) {
                        SceneModel* man = crew[i % 3];
                        if (man != NULL) {
                            man->Draw(0, y, 0, DuelVictoryRotation(-heading), 100, i, timeMs);
                        }
                    }
                } else if (anim == DSA_TavernWin1 || anim == DSA_TavernWin2) {
                    g_spDuelTavernCrew->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
                    g_spDuelBrokenGlass->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, anim, timeMs);
                }
            }
            camera->Draw(0, 0, 0, DuelVictoryRotation(heading), 100, -1, 0);
            camera->SetAnimationTime(anim, timeMs);
            camera->Animate();
            camera->m_bDrawn = false;
            DrawLetterbox(letterbox);
            RenderFrame(0, 0.0f, NULL);
#ifndef PIRATES_MODERN
            Sleep(5);
#endif
            UpdateDuelSounds();
#ifdef PIRATES_MODERN
            timeMs = g_currentScaledInputLogTimeMs - start;
#else
            timeMs = -start - (int)(g_currentScaledInputLogTimeSecs * -1000.0f);
#endif
        } while (timeMs < length);
    }
    // The pirate's ending goes on after the common part.
    if (ending != 0 && !skipped) {
        switch (ending) {
        case 2:
            first = DSA_CrateWinB7;
            last = DSA_CrateWinB8;
            break;
        case 3:
            first = DSA_CrateWinC6;
            last = DSA_CrateWinC10;
            break;
        }
        ending = 0;
        goto again;
    }
    if (g_duelLocation == DST_Ramparts && exploded) {
#ifdef PIRATES_MODERN
        // Widescreen: the white flash covers the whole screen; vanilla's covers the 640 x 480 HUD.
        int screenX;
        int screenY;
        int screenWidth;
        int screenHeight;
        GetHudScreenRect(&screenX, &screenY, &screenWidth, &screenHeight);
        DrawHudQuad(NULL, 0, 0, 0, 0, screenX, screenY, screenWidth, screenHeight, 0xffffffff, 0);
#else
        DrawHudQuad(NULL, 0, 0, 0, 0, 0, 0, g_hudWidth, g_hudHeight, 0xffffffff, 0);
#endif
        RenderFrame(0, 0.0f, NULL);
    }
    if (options != NULL && options->text1.Length() != 0) {
        if (g_duelLocation == DST_Tavern) {
            ShowSnapPicture();
            RenderFrame(0, 2.0f, NULL);
        }
        if (g_duelLocation == DST_Tavern && g_bDuelUberVillain) {
            strcpy(g_strBuffer, options->text1.m_chars);
            StopPreparedMusic(true, false, -1.0f);
            ShowMessageBox(g_hudWidth / 4, g_hudHeight / 5 | 1, "empty.dds", 0, MESSAGE_BOX_NO_TIMEOUT,
                           NULL, NULL, -1, false, false);
        } else {
            // The tavern's criminals, Raymondo and Mendoza too: the criminal's bribe is chosen here (victoryChoice).
            int savedFlags = g_gameFlags;
            strcpy(g_strBuffer, options->text1.m_chars);
            g_gameFlags &= ~GF_InTownScene;
            s_duelVictory.stage = stage;
            s_duelVictory.letterbox = letterbox;
            s_duelVictory.camera = camera;
            s_duelVictory.prop = prop;
            s_duelVictory.props = props;
            s_duelVictory.smoke = smoke;
            s_duelVictory.fighters = fighters;
            s_duelVictory.crew = crew;
            s_duelVictory.duelProps = duelProps;
            s_duelVictory.options = options;
            s_duelVictory.timeMs = 0;
            s_duelVictory.headings[1] = 0;
            s_duelVictory.headings[0] = 0;
            s_duelVictory.y[1] = 0;
            s_duelVictory.x[1] = 0;
            s_duelVictory.y[0] = 0;
            s_duelVictory.x[0] = 0;
            int idle = g_duelIntro == DUEL_INTRO_RAMPARTS ? DSA_UberWin9 : DAN_TavernVictoryIdle;
            s_duelVictory.anims[0] = idle;
            s_duelVictory.anims[1] = idle;
            s_duelVictory.cameraAnim = idle;
            g_pendingScreenFlash = 2.0f;
            StopPreparedMusic(true, false, -1.0f);
            int textHeight = (int)GetHudTextHeight(NULL, g_strBuffer);
            options->victoryChoice = ShowMessageBox(g_hudWidth / 16,
                                            (g_hudHeight - g_hudHeight / 32 - textHeight) & ~1, "", 0,
                                            MESSAGE_BOX_NO_TIMEOUT, DrawDuelVictoryBackground, NULL, -1, false, false);
            g_gameFlags = savedFlags;
        }
    }
    PopCamera();
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, 0.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
}

void PlayDuelDefeat(SceneModel* camera, SceneModel* stage, SceneModel* prop, SceneModel* smoke,
                    NiPointer<SceneModel>* fighters, NiPointer<SceneModel>* enemyCrew, NiPointer<SceneModel>* props,
                    NiPointer<SceneModel>* duelProps, DuelOptions* options)
{
    bool splashed = false;
    if (g_bQuitting) {
        return;
    }
    g_pWater->SetRotation(0, 0, 0);
    g_pWater->SetHeight(0);
    QueuePlaySound3D(S3D_Duel_PHitVoice, fighters[0]->GetRoot()->GetTranslate(), -1, -1, -1, -1, NULL, -1.0f, -1);
    QueuePlaySound3D(S3D_Duel_ThrustHit, fighters[0]->GetRoot()->GetTranslate(), -1, -1, -1, -1, NULL, -1.0f, -1);
    PushSceneCamera(camera, "Camera All");
    SetCameraNearFar(g_spCamera, 1.0f, 100000.0f);
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, -828.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
    SceneModelPtr windowBreak;
    SceneModelPtr outside;
    String outsideTexture;
    if (g_duelLocation == DST_Tavern) {
        // Thrown out through the window: the room is drawn once and taken off, the street outside (a picture behind
        // the window and a model) is drawn instead.
        DrawModelAt(stage, 0, 0, 0, 0, 0, 0, 0, 0, 100);
        stage->Animate();
        stage->Detach();
        stage->SetLightSet(8);
        SetDuelShadowPoints(8, fighters, stage, enemyCrew, NULL);
#ifdef PIRATES_MODERN
        // Widescreen: the screen's own aspect; vanilla passes 16:9 or 4:3 by g_bWidescreen, which nothing sets.
        SetCameraFov(g_spCamera, 77.0f, GetScreenAspect());
#else
        SetCameraFov(g_spCamera, 77.0f, g_bWidescreen ? 16.0f / 9.0f : 4.0f / 3.0f);
#endif
        windowBreak = new SceneModel(g_spSetRoot, "fx_window_break.nif", 0, 0, 0, 0, -1, 0, 0, 0, 0, 0);
        PushScreenState(g_screenId & ~s_duelDefeatScreenClear);
        String name;
        name.Format("tav_%c_duel_out.nif", TavernNationLetter());
        outside = new SceneModel(g_spModelRoot, name.m_chars, 0, 0, 0, 0, -1, 0, 0, 0, 0, 0);
        outside->SetZBuffer(true, false);
        outsideTexture.Format("tav_%c_outside.dds", TavernNationLetter());
        StopSwordTrail(fighters[0]);
        StopSwordTrail(fighters[1]);
    }
    SceneModelPtr bodySplash =
        new SceneModel("fx_splash_body_in_water.nif", 0, g_spCutsceneRoot, 0, 0, 0, 0, -1, 0, 0, 0, 0);
    bodySplash->SetZBuffer(true, false);
    SceneModelPtr letterbox = CreateLetterbox();
    int first = DSA_LoseHitWall;
    int last = DSA_LoseSurrounded;
    switch (g_duelLocation) {
    case DST_ShipDeck2:
        first = DSA_Deck2Lose1;
        last = DSA_Deck2Lose2;
        break;
    case DST_ShipDeck3:
        first = DSA_Deck3Lose1;
        last = DSA_Deck3Lose2;
        break;
    case DST_GardenFountain:
        first = DSA_FountainLose1;
        last = DSA_FountainLose2;
        break;
    case DST_GardenPool:
        first = DSA_FountainLose2;
        last = DSA_FountainLose2;
        break;
    case DST_Tavern:
        first = DSA_TavernLose;
        last = DSA_TavernLose;
        break;
    case DST_Ramparts:
        first = DSA_RampartsLose1;
        last = DSA_RampartsLose2;
        break;
    }
    if (g_duelLocation <= DST_ShipDeck3) {
        stage->SetLightSet(2);
    }
    // With a fleet the player is picked up by another of his ships.
    if (g_duelLocation == DST_ShipDeck1 && g_player.nShips > 1) {
        first = DSA_LoseEscape1;
        last = DSA_LoseEscape2;
    }
    SceneModel* player = NULL;
    SceneModel* opponent = NULL;
    float splashZ;
    if (g_duelLocation == DST_Tavern) {
        PlayEffectAtNode(stage, "dummy_fx_window_break", windowBreak,
                         (int)(windowBreak->GetAnimationDuration(0) * 1000.0f), 100, 100);
    }
    g_pBackgroundStream->BackgroundLoadFinish();
    QueuePlaySound2D(S2D_Duel_CheerSoldiers, -1, -1, -1, NULL, -1.0f, -1);
#ifdef PIRATES_MODERN
    PadLegendScope legend("<A> Skip");
#endif
    PlayDuelPhaseMusic(-1, 4, first, -1);
    StartPreparedMusic();
    for (int anim = first; anim <= last; anim++) {
#ifdef PIRATES_MODERN
        // Exact ms into the animations: whole ones held the pose above 1000 frames a second.
        double timeMs = 0.0;
#else
        int timeMs = 0;
#endif
        int length = (int)(camera->GetAnimationDuration(anim) * 1000.0f);
#ifdef PIRATES_MODERN
        double start = g_currentScaledInputLogTimeMs;
#else
        int start = (int)(g_currentScaledInputLogTimeSecs * 1000.0f);
#endif
        if (length <= 0) {
            continue;
        }
        do {
            int key = GetRawInput(NULL);
            if (IsDuelSceneSkipped(key)) {
                StopPreparedMusic(true, true, -1.0f);
                anim = last + 1;
                break;
            }
            if (g_duelLocation == DST_Tavern) {
                int width = 1013;
                int height = 760;
                NiTexture* texture = LoadInterfaceTexture(outsideTexture.m_chars, 6, 0x85, &width, &height);
                NiTriStrips* picture = DrawHudQuad(texture, 6, 0x85, width, height, 0, 0, g_hudWidth,
                                                g_hudHeight, 0xffffffff, HQF_BACKDROP);
                g_screenId |= s_duelDefeatScreenFlag;
                picture->RemoveProperty(NiProperty::ALPHA);
#ifdef PIRATES_MODERN
                // Widescreen: the 4:3 street picture with black bars beside it; vanilla's fills a 4:3 screen.
                PillarboxFrame();
#endif
            } else {
                stage->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, 0, timeMs);
                if (prop != NULL) {
                    prop->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, 0, timeMs);
                }
            }
            if (smoke != NULL) {
                smoke->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, 0, timeMs);
            }
            if (fighters[1]->GetAnimation(anim) != NULL) {
                opponent = fighters[1]->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, anim, timeMs);
            }
            if (outside != NULL) {
                outside->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, 0, timeMs);
            }
            if (fighters[0]->GetAnimation(anim) != NULL) {
                player = fighters[0]->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, anim, timeMs);
            }
            if (g_duelLocation == DST_Tavern) {
                MoveSceneModelTo(player, g_spCutsceneRoot);
                MoveSceneModelTo(opponent, g_spSetRoot);
                g_bUpdateEffects = 1;
            }
            for (int i = 0; i < 3; i++) {
                if (props[i] != NULL) {
                    props[i]->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, anim, timeMs);
                }
            }
            if (g_duelLocation == DST_ShipDeck1) {
                duelProps[0]->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, anim, timeMs);
            }
            if (anim == DSA_Deck3Lose1 || anim == DSA_Deck2Lose2 || anim == DSA_LoseEscape2) {
                // The player goes overboard: the splash, then he fades as he sinks.
                for (DuelSplash* splash = s_duelSplashes; splash->anim != -1; splash++) {
                    if (splash->anim != anim) {
                        continue;
                    }
                    player->Animate();
                    NiAVObject* pelvis = player->GetRoot()->GetObjectByName("Bip01 Pelvis");
                    if (pelvis == NULL) {
                        continue;
                    }
                    NiPoint3 position = pelvis->GetWorldTranslate();
                    if (!splashed) {
                        if (timeMs < splash->timeMs) {
                            continue;
                        }
                        splashZ = position.z;
                        AddTimedEffect(&g_timedEffects, bodySplash, NULL, (int)position.x, (int)position.y,
                                       (int)position.z, 0, 0, 0, 100, (int)(bodySplash->m_duration * 1000.0f), 100,
                                       -1);
                        QueuePlaySound2D(S2D_Duel_DuelSplash, -1, -1, -1, NULL, -1.0f, -1);
                        splashed = true;
                    }
                    int opacity = (int)(100.0f - (splashZ - position.z) * 0.5f);
                    if (opacity <= 0) {
                        opacity = 0;
                    }
                    if (opacity > 100) {
                        opacity = 100;
                    }
                    player->SetOpacity(opacity, 0);
                }
            }
            if (anim == DSA_LosePov) {
                // The opponent's crew cheering.
                for (int i = DCA_LosePov1; i <= DCA_LosePov9; i++) {
                    SceneModel* man = enemyCrew[i % 3];
                    if (man != NULL) {
                        man->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, i, timeMs);
                    }
                }
            } else if (anim == DSA_LoseSurrounded) {
                for (int i = DCA_LoseSurrounded1; i <= DCA_LoseSurrounded9; i++) {
                    SceneModel* man = enemyCrew[i % 3];
                    if (man != NULL) {
                        man->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, i, timeMs);
                    }
                }
            } else if (anim == DSA_TavernLose) {
                g_spDuelTavernWindow->Draw(0, 0, 0, MakeEulerRotation(0.0f, 0.0f, 0.0f), 100, anim, timeMs);
            }
            PoseSceneCamera(camera, anim, timeMs);
            DrawLetterbox(letterbox);
            RenderFrame(0, 0.0f, NULL);
#ifndef PIRATES_MODERN
            Sleep(5);
#endif
            UpdateDuelSounds();
#ifdef PIRATES_MODERN
            timeMs = g_currentScaledInputLogTimeMs - start;
#else
            timeMs = -start - (int)(g_currentScaledInputLogTimeSecs * -1000.0f);
#endif
        } while (timeMs < length);
    }
    if (options != NULL && options->text2.Length() != 0) {
        int savedFlags = g_gameFlags;
        strcpy(g_strBuffer, options->text2.m_chars);
        g_gameFlags &= ~GF_InTownScene;
        ShowMessageBox(g_hudWidth / 16, g_hudHeight / 4, "snapall", 0, MESSAGE_BOX_NO_TIMEOUT, NULL, NULL, -1,
                       false, false);
        g_gameFlags = savedFlags;
    }
    if (g_duelLocation == DST_Tavern) {
        PopScreenState();
        NiAVObject* node = stage->GetRoot()->GetObjectByName("dummy_fx_window_break");
        if (node != NULL) {
            RemoveTimedEffectsAttachedTo(&g_timedEffects, node);
        }
    }
    PopCamera();
    g_pSkyDome->m_pEntity->SetPosition(0.0f, 0.0f, 0.0f);
    g_pSkyDome->m_pEntity->Update(0.0f);
}

void WaitForBackgroundLoads()
{
    if (g_pSceneModelLoads != NULL) {
        while (PollBackgroundLoads() != 0) {
            Sleep(10);
        }
    }
}

void PreloadDuelIntro(int anim, unsigned int parts, SceneModel* camera, NiPointer<SceneModel>* fighters)
{
    for (int part = anim; part < anim + 16; part++) {
        if (parts & (1 << (part - anim))) {
            int animation = DuelIntroAnimation(part);
            fighters[0]->GetAnimation(animation);
            fighters[1]->GetAnimation(animation);
            camera->GetAnimation(animation);
        }
    }
}

void PreloadDuelAnimations(int first, int end, SceneModel* camera, NiPointer<SceneModel>* fighters,
                           NiPointer<SceneModel>* props)
{
    for (int anim = first; anim < end; anim++) {
        fighters[0]->GetAnimation(anim);
        fighters[1]->GetAnimation(anim);
        camera->GetAnimation(anim);
        if (props != NULL) {
            if (props[0] != NULL) {
                props[0]->GetAnimation(anim);
            }
            if (props[1] != NULL) {
                props[1]->GetAnimation(anim);
            }
            if (props[2] != NULL) {
                props[2]->GetAnimation(anim);
            }
        }
    }
}
