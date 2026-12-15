#ifndef SAILING_DOLPHINS_H
#define SAILING_DOLPHINS_H

#include "game/GameTypes.h"

class SceneModel;

// The dolphins that now and then swim up to the flagship on the world map: a leader and up to two more beside it.
enum {
    DOLPHIN_COUNT = 3,
};

#ifdef PIRATES_MODERN
// The size (percent) the dolphins are drawn at, the map's and the sea life's (SeaLife.cpp), with FIX_SeaLife on; at the
// original's 150 they are hard to see.
const int DOLPHIN_MODERN_SIZE = 250;
#endif

// g_dolphinModel's animations (dolphin.kfm).
enum eDolphinAnimation {
    DA_Swim = 2,
    DA_Surface = 9,
    // The two leaps; each splashes half way through. During DA_LeapSlow the dolphin moves at two thirds of its speed.
    DA_Leap = 20,
    DA_LeapSlow = 21,
};

struct Dolphin {
    int x;            // hi units; 0: no dolphin
    int y;
    int surfacing;    // negative while it comes up (DA_Surface), counted up to 0
    int heading;
    int animation;    // eDolphinAnimation
#ifdef PIRATES_MODERN
    double animationMs;  // into the animation, exact (whole ms held the pose above 1000 frames a second)
#else
    int animationMs;  // into the animation
#endif
    int splashX;      // where the last leap splashed (hi units)
    int splashY;
#ifdef PIRATES_MODERN
    double splashMs;  // into the splash, 0: none; exact
#else
    int splashMs;     // into the splash, 0: none
#endif
};
// The original's layout; the modern build's times are doubles (g_dolphins is not saved).
#ifndef PIRATES_MODERN
typedef char _check_size_Dolphin[sizeof(Dolphin) == 36 ? 1 : -1];
#endif

extern Dolphin g_dolphins[DOLPHIN_COUNT];
extern SceneModel g_dolphinModel;          // dolphin.kfm
// The splash is g_landmarkModels[LANDMARK_MODEL_DOLPHIN_SPLASH] (sailing/WorldLocations loads it).

// Once a frame on the world map: moves the dolphins, steering them alongside the flagship and away from land, plays
// their leaps and splashes, draws them, lets those too far away go; with none left, now and then a new group starts
// out of sight around the flagship.
void UpdateDolphins();

#endif
