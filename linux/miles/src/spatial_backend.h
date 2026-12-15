// A 3D back end that renders the mixer's positioned voices itself (Apple's spatial mixer on macOS, the Linux HRTF
// mixer after it), in place of the stereo pan. miles.cpp fills a block per cycle; the back end owns the output device.
// Plain C++ with no Miles or Windows types: the Apple half is built without the game's compatibility headers.
#pragma once

#include <stdint.h>

namespace milesspatial {

const int VOICE_BUSES = 32;

// One cycle's audio. The back end sets frames and zeroes every buffer; the mixer adds to them and marks the voices.
struct Block {
    int frames;
    float* stereo;                 // interleaved L R, rendered unrotated: the 2D voices and the Bink movies' sound
    float* voice[VOICE_BUSES];     // mono, frames each: a positioned voice at the game's loudness
    bool active[VOICE_BUSES];
    float azimuth[VOICE_BUSES];    // degrees, 0 ahead of the listener, positive to its right
    float elevation[VOICE_BUSES];  // degrees, positive above its horizon
    // Which start of its sample the voice on the bus is playing (never 0 while active): a change means a new voice, even
    // on the same bus, for a back end that keeps state per voice. Optional: the Apple back end ignores it.
    uint32_t start[VOICE_BUSES];

    // Optional: NULL when the back end has no such bus (the voices then go where they went without it).
    // The ambience beds (the game's wind, waves and room tones), stereo like the stereo buffer, but rendered by the
    // back end as a bed that turns with the head instead of an in-head bypass.
    float* ambience;
    bool ambienceActive;
    // The reverb send: mono, the sum of the voices' sends at the scene's amount already applied (the back end only
    // feeds it to its reverb), and what the scene asks of the reverb.
    float* reverb;
    bool reverbActive;
    int room;            // the scene's room, -1 none (the back end keeps the one it has: the send is silent then)
    float reverbAmount;  // 0..1, the scene's amount (already in the reverb buffer)
};

// Called on the back end's own audio thread once per cycle.
typedef void (*RenderFn)(void* user, Block* block);

struct Backend;

// Whether Open can be expected to work here (the components exist), without opening a device.
bool Available();
// Builds the output at the given mixing rate; null when it cannot. description names what was opened. The cycles
// start with Start.
Backend* Open(int rate, RenderFn render, void* user, char* description, int descriptionSize);
bool Start(Backend* backend);
// Stops, waits for a cycle in progress to finish, and frees.
void Close(Backend* backend);
// Milliseconds from mixing a frame to hearing it.
int LatencyMs(Backend* backend);

}  // namespace milesspatial
