#include "audio/AudioManager.h"

#include <string.h>

#include "audio/AudioDefines.h"
#include "audio/AudioScripts.h"
#include "duel/Duel.h"
#include "game/GameGlobals.h"
#include "game/GameTypes.h"
#include "game/ShipSpawn.h"

enum {
    GEYSER_SOUND_RANGE = 5000,  // the landing party hears a geyser this near (hi / 1000)
};

// Whether the name is the sound's name, ignoring case. Only the name's length is compared, so a name that is the start
// of the sound's name matches it too.
static inline bool SoundNameIs(const char* name, const char* soundName)
{
    return _strnicmp(name, soundName, strlen(name)) == 0;
}

// The sounds the animations' text keys name, by the sound context loaded last: 3D at the position for the sailing
// world, the town, the duel and the ship battle, 2D elsewhere. Names the context does not know play nothing.
void AudioManager::PlaySoundByName(bool queued, const char* name, NiPoint3 position) {
    int nation = g_cityStats[g_lastCityVisited].nation % 4;
    int context = m_loadedContexts.back();
    if (context == SC_Sailing) {
        if (SoundNameIs(name, "NAV_GEYSER") && (g_gameFlags & GF_InLandingParty)
            && GetRoughDistanceFromComponents(g_landingParty.xPosHi[0] / 1000 - (int)position.x,
                                              g_landingParty.yPosHi[0] / 1000 - (int)position.y) < GEYSER_SOUND_RANGE) {
            PlaySound3D(true, S3D_Sailing_Geiser, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        }
        if (g_flagshipStormLevel != STORM_Clear) {
            if (SoundNameIs(name, "NAV_THUNDER_LOW")) {
                PlaySound3D(queued, S3D_Sailing_Thunder, NULL, position, -1, -1, -1, -1, 0, NULL, -1.0f);
                return;
            }
            if (SoundNameIs(name, "NAV_THUNDER_MEDIUM")) {
                PlaySound3D(queued, S3D_Sailing_Thunder, NULL, position, -1, -1, -1, -1, 1, NULL, -1.0f);
                return;
            }
            if (SoundNameIs(name, "NAV_THUNDER_HIGH")) {
                PlaySound3D(queued, S3D_Sailing_Thunder, NULL, position, -1, -1, -1, -1, 2, NULL, -1.0f);
                return;
            }
        }
        if (SoundNameIs(name, "NAV_HITGROUND")) {
            PlaySound3D(queued, S3D_Sailing_Dig, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "NAV_THROWDIRT")) {
            PlaySound3D(queued, S3D_Sailing_DirtLand, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        }
    } else if (context == SC_Dance) {
        if (SoundNameIs(name, "DANCE_FOOT_SOFT")) {
            PlaySound2D(queued, S2D_Dance_FootSoft, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DANCE_FOOT_NORM")) {
            PlaySound2D(queued, S2D_Dance_FootNorm, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DANCE_FOOT_HARD")) {
            PlaySound2D(queued, S2D_Dance_FootHard, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DANCE_FOOT_SLIDE")) {
            PlaySound2D(queued, S2D_Dance_FootSlide, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DANCE_FOOT_GAL_NORM")) {
            PlaySound2D(queued, S2D_Dance_FootGalNorm, -1, -1, -1, -1, NULL, -1.0f);
        }
    } else if (context == SC_Town) {
        // As in the original, five keys play another key's sound: the guard's walk plays the guard's run, the run
        // the bonk's grunt, the grunt the guard's fall, the fall the face-down fall and that the guard's walk. The
        // original's ids do not follow Audio3DScripts.csv's rows there. PIRATES_BUGFIX plays the script each key names.
        int script;
        if (SoundNameIs(name, "SNEAK_LANTERN_CRASH")) {
            script = S3D_Town_LanternCrash;
        } else if (SoundNameIs(name, "SNEAK_FOOT_WALK")) {
            script = S3D_Town_SneakWalk;
        } else if (SoundNameIs(name, "SNEAK_FOOT_RUN")) {
            script = S3D_Town_SneakRun;
        } else if (SoundNameIs(name, "SNEAK_FOOT_WALK_GUARD")) {
#ifdef PIRATES_BUGFIX
            script = S3D_Town_SneakWalkGuard;
#else
            script = S3D_Town_SneakRunGuard;
#endif
        } else if (SoundNameIs(name, "SNEAK_FOOT_RUN_GUARD")) {
#ifdef PIRATES_BUGFIX
            script = S3D_Town_SneakRunGuard;
#else
            script = S3D_Town_BonkGrunt;
#endif
        } else if (SoundNameIs(name, "SNEAK_WALL_GRAB")) {
            script = S3D_Town_WallGrab;
        } else if (SoundNameIs(name, "SNEAK_WALL_JUMP")) {
            script = S3D_Town_WallJump;
        } else if (SoundNameIs(name, "SNEAK_WALL_LAND")) {
            script = S3D_Town_WallLand;
        } else if (SoundNameIs(name, "SNEAK_BONK_HIT")) {
            script = S3D_Town_BonkHit;
        } else if (SoundNameIs(name, "SNEAK_BONK_SWOOSH")) {
            script = S3D_Town_BonkSwoosh;
        } else if (SoundNameIs(name, "SNEAK_BONK_GRUNT")) {
#ifdef PIRATES_BUGFIX
            script = S3D_Town_BonkGrunt;
#else
            script = S3D_Town_GuardFall;
#endif
        } else if (SoundNameIs(name, "SNEAK_GUARD_FALL")) {
#ifdef PIRATES_BUGFIX
            script = S3D_Town_GuardFall;
#else
            script = S3D_Town_GuardFallFace;
#endif
        } else if (SoundNameIs(name, "SNEAK_GUARD_FALL_FACE")) {
#ifdef PIRATES_BUGFIX
            script = S3D_Town_GuardFallFace;
#else
            script = S3D_Town_SneakWalkGuard;
#endif
        } else if (SoundNameIs(name, "SNEAK_GETUP_FOOT1")) {
            script = S3D_Town_GetupFoot1;
        } else if (SoundNameIs(name, "SNEAK_GETUP_FOOT2")) {
            script = S3D_Town_GetupFoot2;
        } else if (SoundNameIs(name, "SNEAK_GETUP_HAND")) {
            script = S3D_Town_GetupHand;
        } else if (SoundNameIs(name, "SNEAK_GETUP_LANTERN")) {
            script = S3D_Town_GetupLantern;
        } else if (SoundNameIs(name, "SNEAK_GETUP_SLIDEKNEE")) {
            script = S3D_Town_GetupSlideKnee;
        } else {
            return;
        }
        PlaySound3D(queued, script, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
    } else if ((context >= SC_DuelDeck0 && context <= SC_DuelRampart)
               || (context >= SC_DuelCapt1 && context <= SC_DuelUber)) {
        // The opponent's voices: Hit, Miss, Surr, Taunt and Vict per opponent from S3D_Duel_Capt1Hit, the opponents
        // in the order of their sound contexts from SC_DuelCapt1.
        int opponentVoice = g_duelOpponentSounds * (S3D_Duel_Capt2Hit - S3D_Duel_Capt1Hit);
        // In the tavern a hit or a miss is followed by a sound of its own, not placed.
        NiPoint3 unplaced(-1.0f, -1.0f, -1.0f);
        if (SoundNameIs(name, "DUEL_CLINK")) {
            PlaySound3D(queued, S3D_Duel_Klink, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FEETLAND")) {
            PlaySound3D(queued, S3D_Duel_FeetLand, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_PTHRUST")
#ifdef PIRATES_BUGFIX
                   // The tavern stairs-retreat animations spell the key "DUEL_PTHRUST", which the original never matches.
                   || SoundNameIs(name, "DUEL_PTHRUST")
#endif
        ) {
            PlaySound3D(queued, S3D_Duel_PHitVoice, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_OTHRUST")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Hit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_HIT_THRUST")) {
            PlaySound3D(queued, S3D_Duel_ThrustHit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionLowImpact, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_MISS_SWISH")) {
            PlaySound3D(queued, S3D_Duel_Swish, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionMiss, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_VOICE_PMISSED")) {
            PlaySound3D(queued, S3D_Duel_PMissed, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_OMISSED")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Miss, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_ROPE_CREEK")) {
            PlaySound3D(queued, S3D_Duel_RopeCreak, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_PCHOP")) {
            PlaySound3D(queued, S3D_Duel_PHitVoice, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_OCHOP")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Hit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_HIT_CHOP")) {
            PlaySound3D(queued, S3D_Duel_ChopHit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionHighImpact, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_VOICE_PSLASH")) {
            PlaySound3D(queued, S3D_Duel_PHitVoice, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_OSLASH")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Hit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_HIT_SLASH")) {
            PlaySound3D(queued, S3D_Duel_SlashHit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionHighImpact, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_GAFFSWOOSH")) {
            PlaySound3D(queued, S3D_Duel_GaffSwoosh, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BUCKETNUDGE")) {
            PlaySound3D(queued, S3D_Duel_BucketKick, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BUCKETKICK")) {
            PlaySound3D(queued, S3D_Duel_BucketKick, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_MISS_GAFF")) {
            PlaySound3D(queued, S3D_Duel_GaffMiss, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionBlock, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_GAFF_BREAK")) {
            PlaySound3D(queued, S3D_Duel_GaffHit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionHighImpact, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_MISS_BUCKET")) {
            PlaySound3D(queued, S3D_Duel_BucketMiss, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionBlock, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_HIT_BUCKET")) {
            PlaySound3D(queued, S3D_Duel_BucketHit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
            if (g_duelLocation == DST_Tavern) {
                PlaySound3D(true, S3D_Duel_ReactionHighImpact, NULL, unplaced, -1, -1, -1, -1, -1, NULL, -1.0f);
            }
        } else if (SoundNameIs(name, "DUEL_VOICE_PBUCKET")) {
            PlaySound3D(queued, S3D_Duel_PHitVoice, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_VOICE_OBUCKET")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Hit, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BACKFLIP")) {
            // no sound
        } else if (SoundNameIs(name, "DUEL_JUMP2")) {
            PlaySound3D(queued, S3D_Duel_Jump2, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_GRUNT1")) {
            PlaySound3D(queued, S3D_Duel_Grunt1, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_SWOOSHSWORD")) {
            PlaySound3D(queued, S3D_Duel_SwooshSword, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_CHOPSTEP")) {
            PlaySound3D(queued, S3D_Duel_ChopStep, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_STAFFTAP1")) {
            PlaySound3D(queued, S3D_Duel_StaffTap1, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FOOTSOFT")) {
            PlaySound3D(queued, S3D_Duel_FootSoft, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FOOTHARD")) {
            PlaySound3D(queued, S3D_Duel_FootHard, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_GRUNT2")) {
            PlaySound3D(queued, S3D_Duel_Grunt2, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_PULLSWORDSTEP")) {
            PlaySound3D(queued, S3D_Duel_PullSwordStep, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_SWOOSHSTAFF")) {
            PlaySound3D(queued, S3D_Duel_SwooshStaff, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_GOVFOOT1")) {
            PlaySound3D(queued, S3D_Duel_GovFoot1, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_OHITVOICE_005")) {
            PlaySound3D(queued, opponentVoice + S3D_Duel_Capt1Hit, NULL, position, -1, -1, -1, -1, 5, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_PHITVOICE_005")) {
            PlaySound3D(queued, S3D_Duel_PHitVoice, NULL, position, -1, -1, -1, -1, 5, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BONKHIT_002")) {
            PlaySound3D(queued, S3D_Duel_BonkHit_001, NULL, position, -1, -1, -1, -1, 2, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_PIKESHIELD")) {
            PlaySound3D(queued, S3D_Duel_PikeShield, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FOOTSLIDE2")) {
            PlaySound3D(queued, S3D_Duel_FootSlide2, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_WARRIORFOOT")) {
            PlaySound3D(queued, S3D_Duel_WarriorFoot, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BODYFALL")) {
            PlaySound3D(queued, S3D_Duel_BodyFall, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_SWORDKLINK")) {
            PlaySound3D(queued, S3D_Duel_SwordKlink, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BONKHIT_000")) {
            PlaySound3D(queued, S3D_Duel_BonkHit_000, NULL, position, -1, -1, -1, -1, 0, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_BONKHIT_001")) {
            PlaySound3D(queued, S3D_Duel_BonkHit_001, NULL, position, -1, -1, -1, -1, 1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_CLOTHES1")) {
            PlaySound3D(queued, S3D_Duel_Clothes1, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_OPAHHA")) {
            PlaySound3D(queued, S3D_Duel_OPAhha, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_PCAHHA")) {
            PlaySound3D(queued, S3D_Duel_PCAhha, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FOOTGALNORM")) {
            PlaySound3D(queued, S3D_Duel_FootGalNorm, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "DUEL_FOOTREGULAR1")) {
            PlaySound3D(queued, S3D_Duel_FootRegular1, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        }
    } else if (context >= SC_MansionGeneric && context <= SC_MansionGov) {
        int script;
        Sound2D** handle = NULL;
        if (SoundNameIs(name, "Foot_1")) {
            script = S2D_Mansion_GovFoot1;
        } else if (SoundNameIs(name, "Foot_2")) {
            script = S2D_Mansion_GovFoot2;
        } else if (SoundNameIs(name, "Foot_3")) {
            script = S2D_Mansion_GovFoot3;
        } else if (SoundNameIs(name, "Foot_4")) {
            script = S2D_Mansion_GovFoot4;
        } else if (SoundNameIs(name, "Foot_5")) {
            script = S2D_Mansion_GovFoot5;
        } else if (SoundNameIs(name, "Foot_6")) {
            script = S2D_Mansion_GovFoot6;
        } else if (SoundNameIs(name, "Foot_7")) {
            script = S2D_Mansion_GovFoot7;
        } else if (SoundNameIs(name, "Gal_Foot")) {
            script = S2D_Mansion_GovGalFoot;
        } else if (SoundNameIs(name, "GalFoot_Soft")) {
            script = S2D_Mansion_GovGalFootSoft;
        } else if (SoundNameIs(name, "Foot_Soft")) {
            script = S2D_Mansion_GovFootSoft;
        } else if (SoundNameIs(name, "Foot_Slide")) {
            script = S2D_Mansion_GovFootSlide;
        } else if (SoundNameIs(name, "Jump_Hard")) {
            script = S2D_Mansion_GovJumpHard;
        } else if (SoundNameIs(name, "GruntBut_1")
#ifdef PIRATES_BUGFIX
                   // The butler's animations spell the key "Grunt_But1", which the original's handler never matches.
                   || SoundNameIs(name, "Grunt_But1")
#endif
        ) {
            script = S2D_Mansion_GovGruntBut1;
        } else if (SoundNameIs(name, "GruntBut_2")
#ifdef PIRATES_BUGFIX
                   // The butler's animations spell the key "Grunt_But2", which the original's handler never matches.
                   || SoundNameIs(name, "Grunt_But2")
#endif
        ) {
            script = S2D_Mansion_GovGruntBut2;
        } else if (SoundNameIs(name, "Body_FallBut")) {
            script = S2D_Mansion_GovBodyFallBut;
        } else if (SoundNameIs(name, "Kiss_Hand")) {
            script = S2D_Mansion_GovKissHand;
        } else if (SoundNameIs(name, "Pluck_Grape")) {
            script = S2D_Mansion_GovPluckGrape;
        } else if (SoundNameIs(name, "Swallow_Grape")) {
            script = S2D_Mansion_GovSwallowGrape;
        } else if (SoundNameIs(name, "Staff_Hard")) {
            script = S2D_Mansion_GovStaffHard;
        } else if (SoundNameIs(name, "Staff_Tap")) {
            script = S2D_Mansion_GovStaffTap;
        } else if (SoundNameIs(name, "Staff_Hand")) {
            script = S2D_Mansion_GovStaffHand;
        } else if (SoundNameIs(name, "Tap_Shoulder")) {
            script = S2D_Mansion_GovTapShoulder;
        } else if (SoundNameIs(name, "Clothes_1")) {
            script = S2D_Mansion_GovClothes1;
        } else if (SoundNameIs(name, "Clothes_2")) {
            script = S2D_Mansion_GovClothes2;
        } else if (SoundNameIs(name, "Sword_In")) {
            script = S2D_Mansion_GovSwordIn;
        } else if (SoundNameIs(name, "Sword_Out")) {
            script = S2D_Mansion_GovSwordOut;
        } else if (SoundNameIs(name, "Paper_1")) {
            script = S2D_Mansion_GovPaper1;
        } else if (SoundNameIs(name, "Paper_2")) {
            script = S2D_Mansion_GovPaper2;
        } else if (SoundNameIs(name, "Map_Unroll")) {
            script = S2D_Mansion_GovMapUnroll;
        } else if (SoundNameIs(name, "Map_Tap")) {
            script = S2D_Mansion_GovMapTap;
        } else if (SoundNameIs(name, "Gov_Welcome")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovWelcome;
        } else if (SoundNameIs(name, "Gov_War")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovWar;
        } else if (SoundNameIs(name, "Gov_Letter")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovLetter;
        } else if (SoundNameIs(name, "Gov_PluckPrize")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPluckPrize;
        } else if (SoundNameIs(name, "Gov_Promote")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPromote;
        } else if (SoundNameIs(name, "Gov_Exit")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovExit;
        } else if (SoundNameIs(name, "Gov_Map")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovMap;
        } else if (SoundNameIs(name, "Gov_Congrats1")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovCongrats1;
        } else if (SoundNameIs(name, "Gov_Congrats2")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovCongrats2;
        } else if (SoundNameIs(name, "Gov_ResPlea")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovResPlea;
        } else if (SoundNameIs(name, "Gov_ResDecln1")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovResDecln1;
        } else if (SoundNameIs(name, "Gov_ResDecln2")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovResDecln2;
        } else if (SoundNameIs(name, "Gov_ResAccpt1")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovResAccpt1;
        } else if (SoundNameIs(name, "Gov_ResAccpt2")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovResAccpt2;
        } else if (SoundNameIs(name, "Gov_Peace")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPeace;
        } else if (SoundNameIs(name, "Gov_Mayor")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovMayor;
        } else if (SoundNameIs(name, "Gov_PropHint")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPropHint;
        } else if (SoundNameIs(name, "Gov_DauIntro")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovDauIntro;
        } else if (SoundNameIs(name, "Gov_DancDecln1")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovDancDecln1;
        } else if (SoundNameIs(name, "Gov_DancDecln2")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovDancDecln2;
        } else if (SoundNameIs(name, "Gov_PropPop1")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPropPop1;
        } else if (SoundNameIs(name, "Gov_PropPop2")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovPropPop2;
        } else if (SoundNameIs(name, "Gov_DauRet")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovDauRet;
        } else if (SoundNameIs(name, "Gov_RingGive")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovRingGive;
        } else if (SoundNameIs(name, "Gov_RingNotGive")) {
            handle = &g_governorSpeech;
            script = S2D_MansionGov_GovRingNotGive;
        } else if (SoundNameIs(name, "Dau_Exit")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauExit;
        } else if (SoundNameIs(name, "Dau_Intro")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauIntro;
        } else if (SoundNameIs(name, "Dau_InvDance")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauInvDance;
        } else if (SoundNameIs(name, "Dau_DancDecln")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauDancDecln;
        } else if (SoundNameIs(name, "Dau_PropPop1")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauPropPop1;
        } else if (SoundNameIs(name, "Dau_PropPop2")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauPropPop2;
        } else if (SoundNameIs(name, "Dau_PropPop3")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauPropPop3;
        } else if (SoundNameIs(name, "Dau_DauRet")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauDauRet;
        } else if (SoundNameIs(name, "Dau_RingGive")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRingGive;
        } else if (SoundNameIs(name, "Dau_DancAccpt")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauDancAccpt;
        } else if (SoundNameIs(name, "Dau_RewInfo")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRewInfo;
        } else if (SoundNameIs(name, "Dau_RewItem")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRewItem;
        } else if (SoundNameIs(name, "Dau_RingReq")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRingReq;
        } else if (SoundNameIs(name, "Dau_RingHope")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRingHope;
        } else if (SoundNameIs(name, "Dau_RingNotGive")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauRingNotGive;
        } else if (SoundNameIs(name, "Dau_Foreshadow")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauForeshadow;
        } else if (SoundNameIs(name, "Dau_SDuelAccpt")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauSDuelAccpt;
        } else if (SoundNameIs(name, "Dau_SDuelIntro")) {
            handle = &g_daughterSpeech;
            script = S2D_MansionDau_DauSDuelIntro;
        } else if (SoundNameIs(name, "PC_ButtVox")) {
            script = S2D_Mansion_PCButtVox;
        } else {
            return;
        }
        PlaySound2D(queued, script, -1, -1, -1, -1, handle, -1.0f);
    } else if (context >= SC_Tavern && context <= SC_TavernStrange) {
        int script;
        if (SoundNameIs(name, "Chair_1")) {
            script = S2D_Tavern_TavChair1;
        } else if (SoundNameIs(name, "Chair_2")) {
            script = S2D_Tavern_TavChair2;
        } else if (SoundNameIs(name, "Chair_3")) {
            script = S2D_Tavern_TavChair3;
        } else if (SoundNameIs(name, "Chair_4")) {
            script = S2D_Tavern_TavChair4;
        } else if (SoundNameIs(name, "PCFoot_3")) {
            script = S2D_Tavern_PCFoot3;
        } else if (SoundNameIs(name, "PCFoot_6")) {
            script = S2D_Tavern_PCFoot6;
        } else if (SoundNameIs(name, "PCFoot_7")) {
            script = S2D_Tavern_PCFoot7;
        } else if (SoundNameIs(name, "Map_Drop")) {
            script = S2D_Tavern_TavMapDrop;
        } else if (SoundNameIs(name, "Map_DropHard")) {
            script = S2D_Tavern_TavMapDropHard;
        } else if (SoundNameIs(name, "Map_Open")) {
            script = S2D_Tavern_TavMapOpen;
        } else if (SoundNameIs(name, "Map_PickUp")) {
            script = S2D_Tavern_TavMapPickUp;
        } else if (SoundNameIs(name, "Map_Close")) {
            script = S2D_Tavern_TavMapClose;
        } else if (SoundNameIs(name, "Map_Carry")) {
            script = S2D_Tavern_TavMapCarry;
        } else if (SoundNameIs(name, "Box_Close")) {
            script = S2D_Tavern_TavBoxClose;
        } else if (SoundNameIs(name, "Coin_Flick")) {
            script = S2D_Tavern_TavCoinFlick;
        } else if (SoundNameIs(name, "Coin_Flick2")) {
            script = S2D_Tavern_TavCoinFlick2;
        } else if (SoundNameIs(name, "Coin_Bounce")) {
            script = S2D_Tavern_TavCoinBounce;
        } else if (SoundNameIs(name, "Coin_Catch")) {
            script = S2D_Tavern_TavCoinCatch;
        } else if (SoundNameIs(name, "HandTap_1")) {
            script = S2D_Tavern_TavHandTap1;
        } else if (SoundNameIs(name, "HandTap_2")) {
            script = S2D_Tavern_TavHandTap2;
        } else if (SoundNameIs(name, "HandTap_3")) {
            script = S2D_Tavern_TavHandTap3;
        } else if (SoundNameIs(name, "HandTap_4")) {
            script = S2D_Tavern_TavHandTap4;
        } else if (SoundNameIs(name, "HandTap_5")) {
            script = S2D_Tavern_TavHandTap5;
        } else if (SoundNameIs(name, "HandTap_6")) {
            script = S2D_Tavern_TavHandTap6;
        } else if (SoundNameIs(name, "BootStn_2")) {
            script = S2D_Tavern_TavBootStn2;
        } else if (SoundNameIs(name, "BootStn_3")) {
            script = S2D_Tavern_TavBootStn3;
        } else if (SoundNameIs(name, "BootStn_4")) {
            script = S2D_Tavern_TavBootStn4;
        } else if (SoundNameIs(name, "BootStn_5")) {
            script = S2D_Tavern_TavBootStn5;
        } else if (SoundNameIs(name, "BootStn_6")) {
            script = S2D_Tavern_TavBootStn6;
        } else if (SoundNameIs(name, "BootRug_1")) {
            script = S2D_Tavern_TavBootRug1;
        } else if (SoundNameIs(name, "BootRug_2")) {
            script = S2D_Tavern_TavBootRug2;
        } else if (SoundNameIs(name, "BarmGal_Foot")) {
            script = S2D_Tavern_GalFoot;
        } else if (SoundNameIs(name, "PC_AYes")) {
            script = S2D_Tavern_TavPCAYes;
        } else if (SoundNameIs(name, "Capt_AGreet")) {
            script = S2D_Tavern_TavCaptAGreet;
        } else if (SoundNameIs(name, "Capt_AYes")) {
            script = S2D_Tavern_TavCaptAYes;
        } else if (SoundNameIs(name, "Capt_ANo")) {
            script = S2D_Tavern_TavCaptANo;
        } else if (SoundNameIs(name, "BM_Greet")) {
            script = S2D_TavSpeech_TavBarmGreet;
        } else if (SoundNameIs(name, "BM_Admire")) {
            script = S2D_TavSpeech_TavBarmAdmire;
        } else if (SoundNameIs(name, "BM_Secret")) {
            script = S2D_TavSpeech_TavBarmSecret;
        } else if (SoundNameIs(name, "BM_AGreet")) {
            script = S2D_TavSpeech_TavBarmAGreet;
        } else if (SoundNameIs(name, "BM_Ayes")) {
            script = S2D_TavSpeech_TavBarmAYes;
        } else if (SoundNameIs(name, "BT_GenGreet")) {
            script = S2D_TavSpeech_TavBTGenGreet;
        } else if (SoundNameIs(name, "BT_Sniffles")) {
            script = S2D_TavSpeech_TavBTSniffles;
        } else if (SoundNameIs(name, "BT_Points")) {
            script = S2D_TavSpeech_TavBTPoints;
        } else if (SoundNameIs(name, "BT_AdmGreet")) {
            script = S2D_TavSpeech_TavBTAdmGreet;
        } else if (SoundNameIs(name, "BT_SecGreet")) {
            script = S2D_TavSpeech_TavBTSecGreet;
        } else if (SoundNameIs(name, "BT_Exit")) {
            script = S2D_TavSpeech_TavBTExit;
        } else if (SoundNameIs(name, "MS_OfferItem")) {
            script = S2D_TavStrange_TavMSOfferItem;
        } else if (SoundNameIs(name, "MS_OfferMap")) {
            script = S2D_TavStrange_TavMSOfferMap;
        } else if (SoundNameIs(name, "MS_OfferSecret")) {
            script = S2D_TavStrange_TavMSOfferSecret;
        } else if (SoundNameIs(name, "MS_DeclnItem")) {
            script = S2D_TavStrange_TavMSDeclnItem;
        } else if (SoundNameIs(name, "MS_DeclnMap")) {
            script = S2D_TavStrange_TavMSDeclnMap;
        } else if (SoundNameIs(name, "MS_DeclnSecret")) {
            script = S2D_TavStrange_TavMSDeclnSecret;
        } else if (SoundNameIs(name, "MS_BuyItem")) {
            script = S2D_TavStrange_TavMSBuyItem;
        } else if (SoundNameIs(name, "MS_BuyMap")) {
            script = S2D_TavStrange_TavMSBuyMap;
        } else if (SoundNameIs(name, "MS_BuySecret")) {
            script = S2D_TavStrange_TavMSBuySecret;
        } else {
            return;
        }
        PlaySound2D(queued, script, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
    } else if (context == SC_Carib) {
        if (SoundNameIs(name, "Bag_Catch")) {
            PlaySound2D(queued, S2D_Carib_MShipBagCatch, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Bag_Flip")) {
            PlaySound2D(queued, S2D_Carib_MShipBagFlip, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "BagOMoney_1")) {
            PlaySound2D(queued, S2D_Carib_MShipBagOMoney1, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "BagOMoney_2")) {
            PlaySound2D(queued, S2D_Carib_MShipBagOMoney2, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "BagOMoney_3")) {
            PlaySound2D(queued, S2D_Carib_MShipBagOMoney3, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "BagOmoney_4")) {
            PlaySound2D(queued, S2D_Carib_MShipBagOMoney4, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Pencil_1")) {
            PlaySound2D(queued, S2D_Carib_MShipPencil1, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Pencil_2")) {
            PlaySound2D(queued, S2D_Carib_MShipPencil2, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Pencil_3")) {
            PlaySound2D(queued, S2D_Carib_MShipPencil3, -1, -1, -1, -1, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "SW_Repair")) {
            PlaySound2D(queued, S2D_Carib_MShipSWRepair, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "SW_Sell")) {
            PlaySound2D(queued, S2D_Carib_MShipSWSell, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "SW_Upgrade")) {
            PlaySound2D(queued, S2D_Carib_MShipSWUpgrade, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Merch_Farsight")) {
            PlaySound2D(queued, S2D_Carib_MShipMerchFarsight, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Merch_PCGives")) {
            PlaySound2D(queued, S2D_Carib_MShipMerchPCGives, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Merch_PCRecvs")) {
            PlaySound2D(queued, S2D_Carib_MShipMerchPCRecvs, -1, -1, -1, nation, &g_merchantSpeech, -1.0f);
        } else if (SoundNameIs(name, "Gov_Mayor")) {
            PlaySound2D(queued, S2D_MansionGov_GovMayor, -1, -1, -1, nation, &g_governorSpeech, -1.0f);
        } else if (SoundNameIs(name, "Clothes_1")) {
            PlaySound2D(queued, S2D_Mansion_GovClothes1, -1, -1, -1, -1, NULL, -1.0f);
        } else if (SoundNameIs(name, "Clothes_2")) {
            PlaySound2D(queued, S2D_Mansion_GovClothes2, -1, -1, -1, -1, NULL, -1.0f);
        }
    } else if (context == SC_ShipBattle) {
        if (SoundNameIs(name, "SHIP_EXPLODE")) {
            PlaySound3D(true, S3D_ShipBattle_Explosion, NULL, position, -1, -1, -1, -1, -1, NULL, -1.0f);
        }
    }
}
