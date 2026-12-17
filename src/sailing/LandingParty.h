#ifndef SAILING_LANDINGPARTY_H
#define SAILING_LANDINGPARTY_H

#include "game/GameTypes.h"

// Back on the map at the city after a time away (the prison): the landing party goes ashore again where it was;
// otherwise the fleet is put at the first open water out from the city's harbour, in rings 1000 apart over 24
// directions starting with the harbour's. Then the player's map position is the city's and the storms are placed
// anew.
void ReturnToMapAtCity(int cityIndex);
// The landing party goes ashore: the screen state (landing party), the land textures, the party's models and the
// scenery around the flagship; with placeParty the members are put ahead of the flagship. The flagship moves back
// a little, the camera and the fog switch to the land view, the land sounds start.
void StartLandingParty(bool placeParty);
// The party is back aboard: the sea textures and the canopy again, the party's and the scenery's models deleted,
// the found quest sites taken off the map, the sea fog and sounds; turnAbout turns the flagship round.
void EndLandingParty(bool turnAbout);
// Lines the landing party up on the shore ahead of the flagship, facing its heading; false when the land ahead is
// not a place to go ashore (the party's position is then left where the search stopped).
bool PlaceLandingParty();
#ifdef PIRATES_MODERN
// Whether the party, where it stands, is on land it can go ashore on.
bool IsLandingPartyOnLand();
#endif
// The landing party's first member stands on land above the sea, not on a surface it cannot go ashore on.
bool IsLandingPartyOnLand();
// Hides (opacity 0) the piece of scenery g_landScenery[row][column] when it stands within the radius of the nearest
// landmark of the four map cells around it, and beyond one and a half radii shows it (100).
void HideSceneryNearLandmark(int row, int column);
// Whether (xPosHi, yPosHi) is within the radius of the nearest landmark of the four map cells around it (a found
// treasure-quest site counts, an unfound one does not); *headingFromLandmark receives the heading from that
// landmark to the point.
bool IsNearLandmark(int xPosHi, int yPosHi, int* headingFromLandmark);
// Once the party is more than one place (300000 hi units) from the scenery grid's origin, moves the grid's origin to
// the party: the places still in the grid keep their scenery, the new ones are filled where the ground and the
// canopy allow.
void UpdateLandScenery();
// MoveShip's step while the party is ashore: the scenery around it drawn, the leader walked by the input or towards
// the clicked destination (around landmarks, slower uphill), the others following in a wedge behind it, the storm's
// distance, the digging at a treasure-map site and what it finds (the buried treasure, a lost relative, the lost
// city, Montalban's hideout and its battle and duel), each member drawn. Off land, the party asks whether to return
// to the ship or turn about; back at the ship it returns.
void MoveLandingParty();
#ifdef PIRATES_MODERN
// A loaded Iron-man save made as the hideout's fight started (game/Challenge.h): the fight replayed.
void ReplayIronManHideoutFight();
#endif

// g_landingPartyMoveFlags.
enum eLandingPartyMove {
    LPM_Moved = 0x1,       // a member walked this frame
    LPM_MovedBefore = 0x2,  // in the last frame; the others follow only then
    LPM_AtShip = 0x4,      // the leader is back at the flagship: the party returns when nobody walked
};

// The members' kinds (LandingParty.memberKind), which index g_landingPartyModels: the captain (MainCharTest.kfm)
// leads; of the crewmen (each kind its own crewman model), the diggers dig at a treasure-map site.
enum eLandingPartyMember {
    LPK_None = 0,
    LPK_Captain = 1,
    LPK_Digger = 2,
    LPK_Crewman = 3,
    LANDING_PARTY_KIND_COUNT = 4,
};

// The members' animations (LandingParty.animation).
enum eLandingPartyAnimation {
    LPA_Stand = 0,
    LPA_Walk = 1,          // the leader
    LPA_Idle = 421,        // + member % 4, after the digging
    LPA_FollowWalk = 613,  // a digger; LPA_FollowWalk + 1 for the other crewmen
    LPA_FollowStand = 615,
    LPA_Dig = 616,
};

#endif
