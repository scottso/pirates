#ifndef SAILING_SEALIFE_H
#define SAILING_SEALIFE_H

#include <NiPoint3.h>

#include "game/GameTypes.h"

class SceneModel;

// The creatures' clock stamps and ages, in ms of g_currentScaledInputLogTimeMs: exact in the modern build (whole ms
// held their animations above 1000 frames a second).
#ifdef PIRATES_MODERN
typedef double SeaLifeMs;
#else
typedef int SeaLifeMs;
#endif

// The dolphins and gulls (parrot.kfm) about the flagship on the world map. Ini.ini sets how many of each there may
// be (MaxDolphinz / MaxGullz), how often a new one comes (one frame in DolphinzFreq / GullzFreq) and where:
// dolphins further from land than DolphinzStartAt, gulls within GullzEndAt of it (g_distFromLandMap). Each kind
// shares one model, loaded with the first of its kind and deleted with the last.
// The modern build sets them to 3 / 600 / 3 (dolphins) and 3 / 300 / 2 (gulls) unless Config.ini says otherwise, and
// FIX_SeaLife (Options, Gameplay Fixes) switches both kinds off: nothing new appears, dolphins dive and gulls go home.
// Positions are in world units (hi units / 1000).

// SeaCreature::m_kind.
enum eSeaCreatureKind {
    SCK_Dolphin,
    SCK_Gull,
};

class SeaCreature {
public:
    SeaCreature() { m_bDone = false; }
    virtual ~SeaCreature() {}
    // Once, when the creature has been listed.
    virtual void Start() {}
    // Once a frame; draws the creature, and sets m_bDone to have it removed.
    virtual void Update() {}
    // Before the creature is removed and deleted.
    virtual void OnRemove() {}

    unsigned int m_lifetimeMs;  // a dolphin leaves once it has been out this long
    SeaLifeMs m_startMs;        // g_currentScaledInputLogTimeMs at Start
    NiPoint3 m_position;
    NiPoint3 m_direction;       // of travel; a gull's is not kept at unit length
    float m_speed;              // world units a frame
    int m_kind;                 // eSeaCreatureKind
    int m_state;                // the class's states; also the animation drawn
    bool m_bDone;
};

// SeaDolphin::m_state, which is also its animation of dolphin.kfm (the animations of sailing/Dolphins.h's
// eDolphinAnimation).
enum eSeaDolphinState {
    SDS_Swim = 2,       // alongside the flagship
    SDS_Surface = 9,    // rises from below until it is level with the flagship
    SDS_Dive = 10,      // sinks and fades out, then is done
    SDS_LongLeap = 11,  // ahead at 15 a frame; splashes at 1700 ms
    SDS_Leap = 20,      // ahead at 7.5 a frame; splashes at 900 ms
    SDS_LeapSlow = 21,  // in place; splashes at 1700 ms
};

// A dolphin swims at an offset from the flagship: it steers to keep beside it (and apart from the others), now and
// then leaps, and dives away once its time is up, it falls behind, or the flagship nears land.
class SeaDolphin : public SeaCreature {
public:
    SeaDolphin();
    virtual ~SeaDolphin();
    virtual void Start();
    virtual void Update();

    SeaLifeMs m_stateStartMs;
    NiPoint3 m_offset;            // from the flagship
    int m_unused44[3];
    float m_opacity;              // 0..1
    bool m_bSplashPending;        // the leap has not splashed yet
    SeaLifeMs m_splashStartMs;    // 0: no splash playing
    int m_heading;                // the model's, turned a tenth of the way to the flagship's each frame
    NiPoint3 m_splashPosition;

    static int ms_count;              // dolphins made and not deleted
    static SceneModel* ms_pModel;     // dolphin.kfm
};

// SeaGull::m_state, which is also its animation of parrot.kfm.
enum eSeaGullState {
    SGS_Fly,    // after a point ahead of the flagship, or home
    SGS_Swoop,  // straight at that point, slowing, for at most 4 s
};

// A gull starts at the nearest port and flies after a point ahead of and beside the flagship; out at sea it may turn
// for the nearest port again, and is done when it gets there.
class SeaGull : public SeaCreature {
public:
    SeaGull();
    virtual ~SeaGull();
    virtual void Start();
    virtual void Update();

    NiPoint3 m_home;
    SeaLifeMs m_stateStartMs;
    int m_unused44;
    int m_heading;      // the flagship's while the gull follows it; not read
    bool m_bGoingHome;

    static int ms_count;
    static SceneModel* ms_pModel;     // parrot.kfm
};

// The creatures alive, in the order they came: a singly linked list behind an empty head node. The original's only
// list of this kind.
struct SeaLifeNode {
    SeaCreature* creature;
    SeaLifeNode* next;
};

class SeaLifeList {
public:
    SeaLifeList()
    {
        m_pHead = new SeaLifeNode;
        m_pHead->creature = NULL;
        m_pHead->next = NULL;
        m_pTail = m_pHead;
    }
    // Frees the nodes, the head too; not the creatures.
    ~SeaLifeList();

    void Append(SeaCreature* creature)
    {
        SeaLifeNode* node = new SeaLifeNode;
        m_pTail->next = node;
        m_pTail = node;
        node->creature = creature;
        node->next = NULL;
    }
    // Takes the creature out of the list and deletes it. It must be in the list.
    void Remove(SeaCreature* creature);

    SeaLifeNode* m_pHead;
    SeaLifeNode* m_pTail;
};

extern SeaLifeList g_seaLife;

// Once a frame on the world map: the sea's direction from the flagship's heading, now and then a new dolphin or gull,
// and the update of each one (removing those that are done). The argument is not read.
void UpdateSeaLife(int* unused);
// Frees the list's nodes when the world scene is destroyed (the creatures are left as they are).
void ReleaseSeaLife();

#endif
